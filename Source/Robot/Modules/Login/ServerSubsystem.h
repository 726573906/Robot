
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ServerSubsystem.generated.h"

UENUM(BlueprintType)
enum class ERobotPlayerLifecycleState : uint8
{
	Offline,
	Loading,
	LoadingFailed,
	LoadingExitRequested,
	LoadingDisconnectRequested,
	Ready,
	SavingForExit,
	SavingForExitFailed,
	SavingForDisconnect,
	SavingForDisconnectFailed,
	SaveFailed
};

struct FRobotPlayerLifecycleRecord
{
	FUniqueNetIdRepl UserId;
	FString PlayerAccountId;
	ERobotPlayerLifecycleState State = ERobotPlayerLifecycleState::Offline;
	TSet<FName> PendingLoadParticipants;
	TSet<FName> PendingSaveParticipants;
	/** 只有玩家真正离线后才能执行的运行态清理；主动退出保存失败时全部保留。 */
	TArray<TFunction<void()>> DeferredOfflineActions;
	int64 Generation = 0;
};

/** 异步存档回调携带的玩家生命周期代号；防止超时释放后旧回调命中新会话。 */
struct FRobotPlayerLifecycleContext
{
	FString UserKey;
	int64 Generation = 0;

	bool IsValid() const { return !UserKey.IsEmpty() && Generation > 0; }
};

/**
 * 
 */
UCLASS()
class ROBOT_API UServerSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Deinitialize() override;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnServerStartGame, const FUniqueNetIdRepl&, UserId);

	/** OnServerStartGame 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnServerStartGame OnServerStartGame;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnServerQuitGame, const FUniqueNetIdRepl&, UserId);

	/** OnServerQuitGame 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnServerQuitGame OnServerQuitGame;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnServerPlayerReady, const FUniqueNetIdRepl&, UserId, bool, bLoadSucceeded);
	/** OnServerPlayerReady 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnServerPlayerReady OnServerPlayerReady;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnServerPlayerOffline, const FUniqueNetIdRepl&, UserId, bool, bSaveSucceeded);
	/** OnServerPlayerOffline 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnServerPlayerOffline OnServerPlayerOffline;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnServerAutoSave, const FUniqueNetIdRepl&, UserId);
	/** 统一自动保存事件。参数无效表示世界档，参数有效表示指定玩家档。 */
	UPROPERTY(BlueprintAssignable)
	FOnServerAutoSave OnServerAutoSave;

	void RegisterSaveParticipant(FName ParticipantName);
	void CompletePlayerLoad(const FUniqueNetIdRepl& UserId, FName ParticipantName, bool bSucceeded);
	void CompletePlayerSave(const FUniqueNetIdRepl& UserId, FName ParticipantName, bool bSucceeded);
	bool StartGame(const FUniqueNetIdRepl& UserId);
	/**
	 * 请求退出。主动退出传 true：保存失败留在世界并进入 SaveFailed，玩家可再次请求保存；
	 * 网络断开/踢出传 false：连接已经无法保留，立即由 GameMode/网络层移出世界，后台保存完成后
	 * 释放内存生命周期。断线会不可逆地接管正在进行的主动退出保存，失败或超时也不能等待玩家重试。
	 */
	bool QuitGame(const FUniqueNetIdRepl& UserId, bool bPlayerCanRemainConnected = false);
	/** 模块在退出保存开始时登记清理动作；保存失败且玩家仍在线时绝不执行。 */
	void DeferUntilPlayerOffline(const FUniqueNetIdRepl& UserId, TFunction<void()> Action);
	bool IsPlayerActive(const FUniqueNetIdRepl& UserId) const;
	bool IsPlayerReady(const FUniqueNetIdRepl& UserId) const;
	ERobotPlayerLifecycleState GetPlayerLifecycleState(const FUniqueNetIdRepl& UserId) const;
	/** 存档等待玩家决定恢复时延长加载屏障，避免正常的加载超时先释放生命周期。 */
	void ExtendPlayerLoadTimeout(const FUniqueNetIdRepl& UserId, float AdditionalSeconds);
	/** 请求一次统一自动保存；不会替代交易和登出保存。 */
	void RequestAutoSaveAll();
	/** 捕获当前广播或指定玩家的生命周期代号，供异步存档回调恢复。 */
	FRobotPlayerLifecycleContext CaptureLifecycleContext(const FUniqueNetIdRepl& UserId) const;
	/** 在指定生命周期上下文中同步执行回调；CompletePlayerLoad/Save 会校验该代号。 */
	void ExecuteInLifecycleContext(const FRobotPlayerLifecycleContext& Context,
		TFunction<void()> Callback);
	/** 将服务器生成的玩家身份绑定到当前已认证的平台身份。 */
	bool RegisterPlayerAccountId(const FUniqueNetIdRepl& PlatformUserId, const FString& PlayerAccountId);
	/** 只允许服务器从已认证的平台身份查询玩家身份。 */
	FString GetPlayerAccountId(const FUniqueNetIdRepl& PlatformUserId) const;
	/** 根据服务器玩家身份反查当前在线的平台身份；未在线时返回无效身份。 */
	FUniqueNetIdRepl GetPlatformUserId(const FString& PlayerAccountId) const;

private:
	void BeginSaving(const FString& UserKey, ERobotPlayerLifecycleState SavingState);
	void FinishPlayerOffline(const FString& UserKey, bool bSaveSucceeded, bool bReturnConnectedPlayer);
	void NotifyExitSaveFailed(const FUniqueNetIdRepl& UserId, const FText& Reason) const;
	void ArmLifecycleTimeout(const FString& UserKey, float TimeoutSeconds);
	void ClearLifecycleTimeout(const FString& UserKey);
	void HandleLifecycleTimeout(const FString& UserKey);
	void EnsureAutoSaveTimer();
	void FailPlayerLoading(const FString& UserKey, const FText& Reason);
	/** 所有存档参与者完成一次性加载和完整性校验后，通知客户端进入角色界面。 */
	void NotifyPlayerSaveLoadCompleted(const FUniqueNetIdRepl& UserId) const;
	TSet<FName> SaveParticipants;
	TMap<FString, FRobotPlayerLifecycleRecord> PlayerLifecycles;
	TMap<FString, FString> PlayerAccountIds;
	TMap<FString, FTimerHandle> LifecycleTimeouts;
	FTimerHandle AutoSaveTimer;
	float LoadTimeoutSeconds = 30.0f;
	float SaveTimeoutSeconds = 15.0f;
	float AutoSaveIntervalSeconds = 60.0f;
	int64 NextLifecycleGeneration = 1;
	FRobotPlayerLifecycleContext ActiveLifecycleContext;
};
