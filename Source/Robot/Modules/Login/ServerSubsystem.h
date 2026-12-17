
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "ServerSubsystem.generated.h"

UENUM(BlueprintType)
enum class ERobotPlayerLifecycleState : uint8
{
	Offline,
	Loading,
	Ready,
	Saving,
	SaveTimedOut
};

struct FRobotPlayerLifecycleRecord
{
	FUniqueNetIdRepl UserId;
	FString PlayerAccountId;
	ERobotPlayerLifecycleState State = ERobotPlayerLifecycleState::Offline;
	TSet<FName> PendingLoadParticipants;
	TSet<FName> PendingSaveParticipants;
	bool bLoadSucceeded = true;
	bool bSaveSucceeded = true;
	bool bQuitRequested = false;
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
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnServerSaveTimedOut, const FUniqueNetIdRepl&, UserId);
	/** OnServerSaveTimedOut 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnServerSaveTimedOut OnServerSaveTimedOut;

	void RegisterSaveParticipant(FName ParticipantName);
	void CompletePlayerLoad(const FUniqueNetIdRepl& UserId, FName ParticipantName, bool bSucceeded);
	void CompletePlayerSave(const FUniqueNetIdRepl& UserId, FName ParticipantName, bool bSucceeded);
	bool StartGame(const FUniqueNetIdRepl& UserId);
	bool QuitGame(const FUniqueNetIdRepl& UserId);
	bool IsPlayerActive(const FUniqueNetIdRepl& UserId) const;
	bool IsPlayerReady(const FUniqueNetIdRepl& UserId) const;
	ERobotPlayerLifecycleState GetPlayerLifecycleState(const FUniqueNetIdRepl& UserId) const;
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
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Server|Administration")
	bool Server_ReleaseTimedOutSaveLock(const FString& PlayerAccountId);

private:
	void BeginSaving(const FString& UserKey);
	void ArmLifecycleTimeout(const FString& UserKey, float TimeoutSeconds);
	void ClearLifecycleTimeout(const FString& UserKey);
	void HandleLifecycleTimeout(const FString& UserKey);
	void FailPlayerLoading(const FString& UserKey, const FText& Reason);
	TSet<FName> SaveParticipants;
	TMap<FString, FRobotPlayerLifecycleRecord> PlayerLifecycles;
	TMap<FString, FString> PlayerAccountIds;
	TMap<FString, FTimerHandle> LifecycleTimeouts;
	float LoadTimeoutSeconds = 30.0f;
	float SaveTimeoutSeconds = 15.0f;
	int64 NextLifecycleGeneration = 1;
	FRobotPlayerLifecycleContext ActiveLifecycleContext;
};
