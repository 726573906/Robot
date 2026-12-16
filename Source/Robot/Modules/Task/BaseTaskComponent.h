
#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "Data/TaskProgress.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/ShopNPC/Data/ShopConfigDataAsset.h"
#include "BaseTaskComponent.generated.h"


class UItemConfigDataAsset;
class UTaskConfigDataAsset;
struct FMainTaskConfig;
enum class ETaskState : uint8;
class UBaseTaskParser;
class ARobotPlayerState;
class UTaskNPCInteractionComponent;
class UPurificationInteractionComponent;

USTRUCT()
struct FTaskProgressCollection
{
	GENERATED_BODY()
	UPROPERTY()
	TArray<FTaskProgress> Progresses;
	UPROPERTY()
	int32 LastResetDay = 0;
};

/** 跨任务存档与背包存档的道具消耗日志，用于提交任务和彩蛋任务的宕机恢复。 */
USTRUCT()
struct FTaskItemConsumptionJournal
{
	GENERATED_BODY()
	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FName ComponentKey = NAME_None;
	UPROPERTY()
	FString TaskId;
	UPROPERTY()
	FString ItemId;
	UPROPERTY()
	int64 Count = 0;
	UPROPERTY()
	FTaskProgress PreviousProgress;
	UPROPERTY()
	FTaskProgress TargetProgress;
	UPROPERTY()
	TArray<FItemData> OriginalItems;
};

/** 世界共享净化进度与提交玩家背包之间的可恢复事务。 */
USTRUCT()
struct FPurificationTransactionJournal
{
	GENERATED_BODY()
	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FUniqueNetIdRepl UserId;
	UPROPERTY()
	FName PurificationId = NAME_None;
	UPROPERTY()
	FString TaskId;
	UPROPERTY()
	TArray<FItemData> ItemChanges;
	UPROPERTY()
	bool bInventoryCommitted = false;
};

UCLASS()
class ROBOT_API UTaskSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()
public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	TMap<FName, FTaskProgressCollection> ProgressByComponent;
	/** 无效 UserId 对应世界存档时使用；净化任务由所有玩家共享。 */
	UPROPERTY()
	TMap<FString, FTaskProgress> WorldTaskProgress;
	UPROPERTY()
	TMap<FString, FTaskItemConsumptionJournal> PendingItemConsumptions;
	UPROPERTY()
	TMap<FName, FPurificationTransactionJournal> PendingPurifications;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FTaskStateChanged, const FString&, TaskId, ETaskState, State);

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FTaskInitComplete);

UCLASS(Blueprintable)
class ROBOT_API UBaseTaskComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()
	friend class UTaskSubsystem;

public:
	UBaseTaskComponent(const FObjectInitializer& ObjectInitializer);
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;

public:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void InitializeComponent() override;
	virtual void Register();

protected:
	UPROPERTY()
	TMap<FString, FTaskProgress> TaskProgressMap;
	UPROPERTY()
	TMap<FString, UBaseTaskParser*> TaskMap;

	UBaseTaskParser* GetTaskParser(const FString& TaskType);
	void InitializeClientTasks();
	void InitTaskProgress(TArray<FTaskProgress> Progresses);

public:
	UPROPERTY(ReplicatedUsing = OnRep_TaskCfgKey)
	FName TaskConfigKey;
	UFUNCTION()
	void OnRep_TaskCfgKey();
	UPROPERTY(ReplicatedUsing = OnRep_TaskProgresses)
	TArray<FTaskProgress> ReplicatedTaskProgresses;
	UFUNCTION()
	void OnRep_TaskProgresses();

	void Server_InitTaskProgress(TArray<FTaskProgress> Progresses);
	bool Server_CreateTask(const FString& TaskId, bool bAutoAccept = false);
	bool Server_CreateTasksForNPC(FName NPCGroupId, FName SeasonId, TArray<FString>& OutCreatedTaskIds);
	bool Server_IsTaskCompleted(const FString& TaskId) const;
	bool Server_CompleteTask(const FString& TaskId);
	bool Server_SubmitTask(const FString& TaskId, FName NPCId);

	/** OnTaskStateChanged 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FTaskStateChanged OnTaskStateChanged;
	/** OnTaskInitComplete 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FTaskInitComplete OnTaskInitComplete;

	UPROPERTY(ReplicatedUsing = OnRep_NewProgress)
	FTaskProgress NewProgress;
	UFUNCTION()
	void OnRep_NewProgress();
	UFUNCTION(Reliable, Server)
	void Req_SetProgress(FTaskProgress Progress);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Task")
	bool Server_SetProgress(FTaskProgress Progress);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Task")
	bool Server_AddProgress(const FString& TaskId, int32 Delta);
	/** 由服务器玩法系统派发事件，按任务 TaskType/Data1 自动推进匹配任务。 */
	bool Server_HandleGameplayEvent(const FName& EventType, const FString& TargetId, int32 Delta = 1);
	/** 纯匹配函数，供服务器事件分发和自动化测试共享同一份类型契约。 */
	static bool MatchesGameplayEvent(const FMainTaskConfig& Config, const FName& EventType,
		const FString& TargetId, bool bHasRequiredItem, bool bPrerequisiteTaskCompleted,
		int32 DefaultDelta, int32& OutProgressDelta);
	/** 客户端按具体任务类获取当前已创建任务。 */
	UFUNCTION(BlueprintCallable, Category="Task", meta=(DeterminesOutputType="ParserClass"))
	TArray<UBaseTaskParser*> Client_GetTasksByParserClass(TSubclassOf<UBaseTaskParser> ParserClass) const;
	UFUNCTION(BlueprintCallable, Category="Task")
	TArray<UBaseTaskParser*> Client_GetTasksByType(const FString& TaskType) const;
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Task|Request")
	void Req_InteractTaskNPC(AActor* NPCActor);
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Task|Request")
	void Req_AcceptTask(const FString& TaskId);
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Task|Request")
	void Req_CompleteTask(AActor* NPCActor, const FString& TaskId);
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Task|Request")
	void Req_ClaimTaskReward(AActor* NPCActor, const FString& TaskId);
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Task|Request")
	void Req_SubmitPurification(AActor* PurificationActor);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Task")
	bool Server_AcceptTask(const FString& TaskId);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Task")
	bool Server_ClaimReward(const FString& TaskId);
	bool Server_ResetDailyTasks(int32 CurrentDay, int32& OutResetCount);
	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="Task")
	bool Server_TryGrantTaskReward(const FString& TaskId, const FString& RewardSpec, const FString& ClaimId);
	virtual bool Server_TryGrantTaskReward_Implementation(const FString& TaskId, const FString& RewardSpec,
		const FString& ClaimId);

private:
	UDataTable* GetTaskConfig();
	const FMainTaskConfig* FindTaskConfig(const FString& TaskId) const;
	void CompleteRewardClaim(const FString& TaskId, const FString& ClaimId, bool bInventorySaved);
	void NotifyTaskCompleted(const FMainTaskConfig& Config);
	int32 GetCurrentGameDay() const;
	FName GetCurrentSeasonId() const;
	bool HasRequiredItem(const FString& ItemId, int64 Count = 1) const;
	void ApplyTransactionProgress(const FTaskProgress& Progress);
	bool IsMainTaskAvailable(const FMainTaskConfig& Config) const;
	TSet<FString> PendingRewardClaims;
	TSet<FString> PendingItemConsumptions;

	UTaskConfigDataAsset* GetTaskConfigDataAsset();
};

/** 服务器权威任务进度存档；不包含 UI 逻辑。 */
UCLASS()
class ROBOT_API UTaskSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void InitializeTaskComponent(UBaseTaskComponent* Component);
	/** 向指定玩家的全部任务组件派发服务器权威玩法事件。 */
	void Server_NotifyGameplayEvent(const FUniqueNetIdRepl& UserId, const FName& EventType,
		const FString& TargetId = FString(), int32 Delta = 1);
	void Server_SubmitPurification(const FUniqueNetIdRepl& UserId, FName PurificationId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	/** 以可恢复事务消耗任务道具；返回 true 表示事务已受理。 */
	bool BeginItemConsumption(UBaseTaskComponent* Component, const FString& TaskId,
		const FString& ItemId, int64 Count, int32 ProgressDelta);
	bool IsPurificationCompleted(FName PurificationId) const;
	void SaveTaskComponent(UBaseTaskComponent* Component,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());

protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	void BindServer(FSubsystemCollectionBase& Collection);
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);
	void EnsureDailyResetTimer();
	void RunDailyResetCheck();
	void EnsureWorldTasksLoaded();
	void ApplyWorldTaskProgressToPlayers(const FString& TaskId, const FTaskProgress& Progress);
	void RecoverPendingItemConsumptions(const FUniqueNetIdRepl& UserId);
	void RecoverPendingPurifications(const FUniqueNetIdRepl& UserId);
	void ContinuePurification(const FUniqueNetIdRepl& UserId, FName PurificationId,
		const FRobotWriteSaveCallback& Callback);
	/** 净化阶段写盘失败后按次数重试，耗尽时释放锁并保留日志等待登录恢复。 */
	void SchedulePurificationRetry(const FUniqueNetIdRepl& UserId, FName PurificationId,
		const FRobotWriteSaveCallback& Callback);
	void FinishPurification(const FUniqueNetIdRepl& UserId, FName PurificationId,
		const FRobotWriteSaveCallback& Callback);
	void ContinueItemConsumption(const FUniqueNetIdRepl& UserId, const FString& TransactionId);
	void FinishItemConsumption(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		bool bCommitted);
	UBaseTaskComponent* FindTaskComponent(const FUniqueNetIdRepl& UserId, FName ComponentKey) const;
	FTaskProgress MakePlayerWorldTaskProgress(UBaseTaskComponent* Component, const FString& TaskId,
		const FTaskProgress& WorldProgress) const;
	FTimerHandle DailyResetTimer;
	bool bWorldTasksReady = false;
	bool bWorldTasksLoading = false;
	TSet<FName> PendingPurificationIds;
	/** 净化事务阶段写盘的累计重试次数，避免失败后当前会话永久卡住。 */
	TMap<FName,int32> PurificationRetryCounts;
};

#define TASK_INIT_PARSER(ClassName, FTaskCfg)\
void ClassName##::Client_InitTasks(UDataTable* Task, TArray<FTaskProgress> Progresses)\
{\
	if(!HasAuthority())\
	{\
		for (const auto Key : Task->GetRowNames())\
		{\
			if (const auto Cfg = Task->FindRow<FTaskCfg>(Key, ""))\
			{\
				if (UBaseTaskParser* Parser = GetTaskParser(Cfg->TaskType))\
				{\
					TaskMap.Add(Cfg->TaskId, Parser);\
				}\
			}\
		}\
		InitTaskProgress(Progresses);\
		OnTaskInitComplete.Broadcast();\
	}\
}
