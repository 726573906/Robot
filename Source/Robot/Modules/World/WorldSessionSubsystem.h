#pragma once

#include "CoreMinimal.h"
#include "CommonSessionSubsystem.h"
#include "OnlineSessionSettings.h"
#include "Robot/Modules/CharacterProfile/Data/CharacterProfile.h"
#include "Robot/Modules/World/Data/RobotWorldInfoItem.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "WorldSessionSubsystem.generated.h"

class APlayerController;

UENUM(BlueprintType)
enum class ERobotWorldOperationResult : uint8
{
	/** 操作成功完成。 */
	Success,
	/** 请求对象、地图、名称或本地玩家无效。 */
	InvalidRequest,
	/** 角色档案尚未读取完成。 */
	CharacterProfileNotLoaded,
	/** 当前账号尚未完成首次创角。 */
	CharacterRequired,
	/** 服务世界注册表尚未准备完成。 */
	RegistryNotReady,
	/** 世界注册记录写入失败。 */
	RegistrySaveFailed,
	/** 已有创建或加入操作正在执行。 */
	Busy,
	/** 目标在线世界没有剩余位置。 */
	Full,
	/** 在线创建、搜索或加入超过允许时间。 */
	Timeout,
	/** 在线会话服务返回失败。 */
	OnlineError
};

/** 世界列表完成本地注册表与在线搜索合并后的事件。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnRobotWorldListLoaded, bool, bSucceeded, const FText&, Message);
/** 世界创建、重新开启或加入操作的统一结果事件。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnRobotWorldOperationFinished, ERobotWorldOperationResult, Result, const FText&, Message);

/** 在线世界发现、创建和加入模块；角色档案与服务注册表通过独立子系统提供。 */
UCLASS()
class ROBOT_API UWorldSessionSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** 初始化依赖子系统并绑定 CommonSession 回调。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** 清理请求状态、计时器和所有外部委托。 */
	virtual void Deinitialize() override;

	/** 读取服务世界注册表并刷新在线服务器列表。 */
	UFUNCTION(BlueprintCallable, Category="World Session")
	void Req_LoadWorldList();

	/** 返回注册表与在线搜索合并后的世界列表。 */
	UFUNCTION(BlueprintCallable, Category="World Session")
	void GetWorldList(TArray<URobotWorldInfoItem*>& OutWorlds);

	/** 以同一 WorldId 和名称创建世界及绑定会话；任一侧失败都会回滚整个事务。 */
	UFUNCTION(BlueprintCallable, Category="World Session")
	void Req_CreateWorldSession(APlayerController* HostingPlayer, const FString& WorldName, int32 MaxPlayerCount, FPrimaryAssetId MapId, bool bPublic = true);

	/** 重新开启离线世界并创建同名绑定会话，沿用原 WorldId 和独立存档。 */
	UFUNCTION(BlueprintCallable, Category="World Session")
	void Req_OpenWorld(APlayerController* HostingPlayer, URobotWorldInfoItem* WorldItem);

	/** 加入在线世界；必须已经读取并创建角色。 */
	UFUNCTION(BlueprintCallable, Category="World Session")
	void Req_JoinWorld(URobotWorldInfoItem* WorldItem);
	/** 处理平台邀请携带的搜索结果，并执行同样的世界绑定校验。 */
	void Req_JoinInvitedWorld(UCommonSession_SearchResult* SearchResult);
	/** 返回主菜单或切换账号时清理尚未完成的本地世界请求。 */
	void ResetLocalSessionState();

	/** 服务世界列表加载完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="World Session")
	FOnRobotWorldListLoaded OnWorldListLoaded;

	/** 世界及其绑定会话创建完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="World Session")
	FOnRobotWorldOperationFinished OnWorldCreateFinished;

	/** 世界加入完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="World Session")
	FOnRobotWorldOperationFinished OnWorldJoinFinished;

private:
	/** 确认本地账号档案已加载且已经完成创角。 */
	bool CheckCharacterGate(FOnRobotWorldOperationFinished& ResultEvent) const;
	/** 从唯一世界信息生成同 WorldId、同名称的在线会话请求。 */
	UCommonSession_HostSessionRequest* BuildCreateRequest(FRobotWorldInfo WorldInfo);
	/** 启动公开在线世界搜索和超时保护。 */
	void StartOnlineSearch();
	/** 注册表与在线搜索都结束后合并并广播世界列表。 */
	void TryFinishWorldListLoad();
	/** 按 WorldId 合并离线注册世界与在线会话，并校验绑定配置。 */
	void RebuildMergedWorldList();
	/** 处理绑定会话创建结果，并在失败时回滚新世界注册记录。 */
	void HandleCreateSessionComplete(const FOnlineResultInformation& Result);
	/** 处理在线世界加入结果。 */
	void HandleJoinSessionComplete(const FOnlineResultInformation& Result);
	/** 解析并校验在线搜索结果中的世界绑定字段。 */
	void HandleFindSessionsComplete(bool bSucceeded, const FText& ErrorMessage);
	/** 创建事务超时时清理会话、上下文和待回滚注册记录。 */
	void HandleCreateTimeout();
	/** 加入超时时清理待加入世界和当前世界上下文。 */
	void HandleJoinTimeout();
	/** 搜索超时时结束本轮列表请求。 */
	void HandleSearchTimeout();
	/** 客户端旅行前附加世界 ID 和已保存角色名。 */
	void HandlePreClientTravel(FString& URL);

	/** 接收服务世界注册表读取结果。 */
	UFUNCTION()
	void HandleRegistryLoaded(bool bSucceeded);
	/** 创角成功后自动继续此前暂存的加入请求。 */
	UFUNCTION()
	void HandleCharacterCreated(bool bSucceeded, const FRobotCharacterProfile& Profile, const FText& Message);
	/** 已有角色档案读取成功后自动继续此前暂存的加入请求。 */
	UFUNCTION()
	void HandleCharacterProfileLoaded(bool bSucceeded, bool bHasCharacter, const FRobotCharacterProfile& Profile);
	/** 将世界列表错误转入客户端统一提示通道。 */
	UFUNCTION()
	void HandleWorldListPrompt(bool bSucceeded, const FText& Message);
	/** 将创建和加入结果转入客户端统一提示通道。 */
	UFUNCTION()
	void HandleWorldOperationPrompt(ERobotWorldOperationResult Result, const FText& Message);

	/** 将用户输入规范为可持久化、可进入旅行 URL 的世界名称。 */
	static FString SanitizeWorldName(const FString& WorldName);
	/** 返回用于过滤不兼容在线会话的本地网络版本。 */
	static FString GetCurrentBuildVersion();
	/** 会话绑定的稳定世界 ID 字段名。 */
	static FName GetWorldIdSetting() { return TEXT("WorldId"); }
	/** 世界持久记录显示名称字段名。 */
	static FName GetWorldNameSetting() { return TEXT("WorldName"); }
	/** 世界唯一创建者稳定账号键字段名。 */
	static FName GetCreatorUserKeySetting() { return TEXT("CreatorUserKey"); }
	static FName GetCreatorPlayerAccountIdSetting() { return TEXT("CreatorPlayerAccountId"); }
	/** 在线会话显示名称字段名；其值必须与 WorldName 完全相同。 */
	static FName GetSessionNameSetting() { return TEXT("SessionName"); }
	/** 世界地图主资产字段名。 */
	static FName GetMapIdSetting() { return TEXT("MapId"); }
	/** 世界和会话共用的最大玩家数字段名。 */
	static FName GetMaxPlayersSetting() { return TEXT("MaxPlayers"); }
	/** 会话是否允许公开列表发现的字段名。 */
	static FName GetPublicSetting() { return TEXT("IsPublic"); }
	/** 用于拒绝网络协议不兼容会话的版本字段名。 */
	static FName GetBuildVersionSetting() { return TEXT("BuildVersion"); }

	/** 当前正在执行的在线搜索请求；非空时拒绝重复搜索。 */
	UPROPERTY(Transient)
	TObjectPtr<UCommonSession_SearchSessionRequest> ActiveSearchRequest;
	/** 与 OnlineWorlds 下标严格对应的原始在线搜索结果。 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UCommonSession_SearchResult>> SearchResults;
	/** 提供给蓝图界面的注册表与在线会话合并列表。 */
	UPROPERTY(Transient)
	TArray<TObjectPtr<URobotWorldInfoItem>> MergedWorldItems;
	/** 尚未创角时暂存的加入目标；创角保存成功后自动续接加入。 */
	UPROPERTY(Transient)
	TObjectPtr<URobotWorldInfoItem> PendingCharacterJoin;
	/** 本轮在线搜索中通过绑定和版本校验的世界数据。 */
	TArray<FRobotWorldInfo> OnlineWorlds;
	/** 正在创建或重新开启的世界；会话完成前保留用于提交或回滚。 */
	TOptional<FRobotWorldInfo> PendingCreateWorld;
	/** 正在加入的在线世界，用于失败或超时时清理上下文。 */
	TOptional<FRobotWorldInfo> PendingJoinWorld;
	/** 发起创建绑定会话的本地 PlayerController 弱引用。 */
	TWeakObjectPtr<APlayerController> PendingHostingPlayer;
	/** 是否正在执行世界与会话创建事务。 */
	bool bCreateInProgress = false;
	/** 当前创建失败时是否需要删除本轮新写入的世界注册记录。 */
	bool bPendingCreateRegistrationRollback = false;
	/** 是否正在执行在线世界加入。 */
	bool bJoinInProgress = false;
	/** 本轮世界列表请求中的注册表读取是否已经结束。 */
	bool bRegistryLoadFinished = false;
	/** 本轮世界列表请求中的注册表读取是否成功。 */
	bool bRegistryLoadSucceeded = false;
	/** 本轮世界列表请求中的在线搜索是否已经结束。 */
	bool bSearchFinished = false;
	/** 本轮世界列表请求中的在线搜索是否成功。 */
	bool bSearchSucceeded = false;
	/** CommonSession 创建完成原生委托句柄。 */
	FDelegateHandle CreateSessionCompleteHandle;
	/** CommonSession 加入完成原生委托句柄。 */
	FDelegateHandle JoinSessionCompleteHandle;
	/** CommonSession 客户端旅行前原生委托句柄。 */
	FDelegateHandle PreClientTravelHandle;
	/** 世界会话创建事务超时计时器。 */
	FTimerHandle CreateTimeoutHandle;
	/** 在线世界加入超时计时器。 */
	FTimerHandle JoinTimeoutHandle;
	/** 在线世界搜索超时计时器。 */
	FTimerHandle SearchTimeoutHandle;
	/** 世界与会话创建事务允许的最长秒数。 */
	float CreateTimeoutSeconds = 20.0f;
	/** 加入在线世界允许的最长秒数。 */
	float JoinTimeoutSeconds = 20.0f;
	/** 搜索在线世界允许的最长秒数。 */
	float SearchTimeoutSeconds = 15.0f;
};
