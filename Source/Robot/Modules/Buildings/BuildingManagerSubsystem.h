
#pragma once

#include "CoreMinimal.h"
#include "BaseBuilding.h"
#include "Cfgs/PostAreaItemRequest.h"
#include "Data/BuildingDatas.h"
#include "Data/BuildingGroup.h"
#include "Data/BuildingItem.h"
#include "Data/BuildingRepairData.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "BuildingManagerSubsystem.generated.h"

class UBuildingDataSaveGame;
struct FBuildingRepairItemRequest;

/** 建筑 Actor 用于运行时识别的统一标签。 */
static const FString BuildingActorTag = "Building";

/** 服务器权威建筑创建、拆除、流送、事务、生命值和世界存档管理器。 */
UCLASS()
class ROBOT_API UBuildingManagerSubsystem : public USaveGameSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	/** 初始化建筑配置、服务器事件和世界存档依赖。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** 解除外部事件并清理运行时建筑状态。 */
	virtual void Deinitialize() override;
	/** 更新建造状态、销毁恢复、事务恢复和自动保存。 */
	virtual void Tick(float DeltaTime) override;

	/** 返回建筑管理器 Tick 的统计标识。 */
	virtual TStatId GetStatId() const override
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(UIslandAreaStreamingSubsystem, STATGROUP_Tickables);
	};
	/** 单个建筑 Actor 异步生成完成回调。 */
	DECLARE_DYNAMIC_DELEGATE_OneParam(FOnBuildingSpawned, ABaseBuilding*, Actor);
	/** 建筑建造完成事件。 */
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnBuildingCompleted, FString, UniqueId, ABaseBuilding*, BuildingActor);
	/** 建筑 Actor 流送完成并可使用事件。 */
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnBuildingActorReady, FString, UniqueId, ABaseBuilding*, BuildingActor);
	/** 服务器上建筑由 Building 状态切换为 Complete 时触发；未流送时 BuildingActor 可为空。 */
	UPROPERTY(BlueprintAssignable, Category="Building")
	FOnBuildingCompleted OnBuildingCompleted;
	/** 建筑 Actor 完成流送和数据初始化时触发。 */
	UPROPERTY(BlueprintAssignable, Category="Building")
	FOnBuildingActorReady OnBuildingActorReady;

	/** 在权威世界状态中创建一座建筑，可用于新建或存档恢复。 */
	bool CreateBuilding(const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId, const FString& OwnerUserId, const FString& ExistingUniqueId = FString(), int64 ExistingDuration = 0, EBuildingState ExistingState = EBuildingState::Building, bool bSaveImmediately = true, int64 ExistingBuildStartTime = 0, int64 ExistingBuildTime = -1, bool bValidatePlacement = true, float ExistingMaxHealth = -1.0f, float ExistingCurrentHealth = -1.0f, int32 ExistingItemValue = -1, const FBuildingRepairData& ExistingRepairData = FBuildingRepairData(), const FControlConsoleBuildingData& ExistingControlConsoleData = FControlConsoleBuildingData());
	/** 从权威世界状态移除建筑并返回对应建筑道具 ID 和实例值。 */
	bool RemoveBuilding(const FString& UniqueId, FString& ItemId, int32& NewValue, bool bSaveImmediately = true, bool bDiscardContainedItems = false);
	/** 以背包和世界双存档事务创建建筑。 */
	void CreateBuildingTransactional(const FUniqueNetIdRepl& UserId, const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId, int32 InventorySlot, int32 ItemValue, const FRobotWriteSaveCallback& Callback);
	/** 以世界和背包双存档事务拆除建筑并返还道具。 */
	void RemoveBuildingTransactional(const FUniqueNetIdRepl& UserId, const FString& UniqueId, int32 InventorySlot, const FRobotWriteSaveCallback& Callback);
	/** 在客户端创建非权威建筑预览 Actor。 */
	void Client_PreviewBuilding(const FString& ItemId, const FTransform& Transform, FOnBuildingSpawned OnSpawned);
	/** 更新客户端建筑预览变换。 */
	void Client_UpdateBuildingPreview(ABaseBuilding* PreviewBuilding, const FTransform& Transform) const;
	/** 销毁客户端建筑预览。 */
	void Client_DestroyBuildingPreview(ABaseBuilding* PreviewBuilding);
	/** 检查客户端预览位置是否满足放置规则。 */
	bool Client_CheckPlacement(const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId) const;
	/** 在服务器上校验指定玩家是否可创建目标建筑。 */
	bool CheckCreateBuilding(const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId, const FString& OwnerUserId, const FString& LegacyOwnerUserId = FString()) const;
	/** 操控台统一读取的直接子建筑快照；未流送的子建筑也会返回。 */
	bool GetDirectChildBuildingData(const FString& ParentUniqueId, TArray<FBuildingData>& OutChildren) const;
	/** 修改操控台子建筑运行数据并标记世界存档脏状态。 */
	bool SetBuildingControlConsoleData(const FString& UniqueId, const FControlConsoleBuildingData& Data);
	/** 在服务器上校验建筑归属、容器状态和功能状态是否允许拆除。 */
	bool CheckRemoveBuilding(const FString& UniqueId, const FString& OwnerUserId, const FString& LegacyOwnerUserId = FString(), bool* bOutStorageNotEmpty = nullptr, bool* bOutStorageBusy = nullptr, bool* bOutCraftingNotEmpty = nullptr, bool* bOutCraftingBusy = nullptr, bool* bOutFeatureBusy = nullptr) const;
	/** 返回建筑唯一 ID 对应的建筑道具 ID。 */
	FString GetItemIdByUniqueId(const FString& UniqueId) const;
	/** 返回建筑唯一 ID 对应的世界变换。 */
	bool GetBuildingTransform(const FString& UniqueId, FTransform& OutTransform) const;
	/** 返回建筑唯一 ID 对应的完整保存数据和道具实例值。 */
	bool GetBuildingDataByUniqueId(const FString& UniqueId, FBuildingData& OutData, int32& OutItemValue) const;
	/** 返回已流送建筑 Actor；未流送时返回空，由调用方决定是否拒绝实时交互。 */
	ABaseBuilding* GetBuildingActorByUniqueId(const FString& UniqueId) const;
	/** 判断指定道具 ID 是否存在可放置建筑配置。 */
	bool IsBuildingItemConfigured(const FString& ItemId) const;
	/** 判断指定道具 ID 是否配置为目标建筑 Actor 类型。 */
	bool IsBuildingItemConfiguredAsClass(const FString& ItemId, TSubclassOf<ABaseBuilding> RequiredClass) const;
	/** 从世界建筑数据中查找指定类型最近的已完成可交互建筑，包含尚未流送的建筑。 */
	bool FindNearestCompletedBuildingTransformByClass(TSubclassOf<ABaseBuilding> RequiredClass, const FVector& ReferenceLocation, FTransform& OutTransform, TSubclassOf<ABaseBuilding>& OutBuildingClass) const;
	/** 更新建筑道具实例值并把变更标记为需要写入世界存档。 */
	bool SetBuildingItemValue(const FString& UniqueId, int32 NewValue);
	/** 为系统初始化建筑绑定稳定 Key；Key 会随世界建筑存档保存。 */
	bool SetSystemBuildingKey(const FString& UniqueId, const FString& SystemKey);
	/** 在服务器上扣除建筑生命值，并在归零时启动可恢复的攻击销毁事务。 */
	float ApplyBuildingDamage(const FString& UniqueId, float DamageAmount);
	/** 客户端检查建筑维修入口是否具备基本条件。 */
	bool Client_CanStartBuildingRepair(const ABaseBuilding* Building,
		const TArray<FBuildingRepairItemRequest>& Requests) const;
	/** 服务器提交建筑维修道具，扣除成功并写入维修任务后才返回成功。 */
	void Server_StartBuildingRepair(const FUniqueNetIdRepl& UserId, ABaseBuilding* Building,
		const TArray<FBuildingRepairItemRequest>& Requests, TFunction<void(bool)> Callback);
	/** 判断建筑树当前是否被拆除、销毁或其他建筑事务锁定。 */
	bool IsBuildingInteractionBlocked(const FString& UniqueId) const;
	/** 判断建筑是否仍处于服务器权威拆除事务或攻击销毁事务中。 */
	bool IsBuildingRemovalPending(const FString& UniqueId) const;

	/** 使用世界存档快照初始化全部建筑树。 */
	bool InitBuildings(const TArray<FBuildingDatas>& Buildings);
	/** 生成当前全部建筑树的世界存档快照。 */
	TArray<FBuildingDatas> GetBuildings();
	/** 判断建筑分区流送队列是否已经完成。 */
	bool IsFinished();

	/** 判断建筑分区的 Actor 卸载是否已经完成。 */
	bool IsDespawnComplete();
	/** 返回排除服务器离线时间的世界建筑运行秒。 */
	int64 GetNow() const;
	/** 立即提交当前建筑世界存档。 */
	void SaveBuildings(const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());

protected:
	/** 返回当前世界建筑存档的稳定所有者键。 */
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	/** 建筑数据始终使用世界存档作用域。 */
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	/** 返回建筑世界存档槽名称。 */
	virtual FString GetSlotName() const override;
	/** 返回建筑世界存档类型。 */
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual bool CanParticipateInUnifiedAutoSave(const FUniqueNetIdRepl& UserId) const override;
	virtual bool PrepareDataForUnifiedSave(const FUniqueNetIdRepl& UserId) override;
	/** 初始化空建筑世界存档。 */
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	/** 绑定服务器玩家生命周期和建筑存档参与者。 */
	void BindServer(FSubsystemCollectionBase& Collection);
	/** 玩家进入世界时加载或复用建筑世界存档。 */
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	/** 玩家退出世界时提交建筑世界存档。 */
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	/** 向指定玩家报告建筑存档加载结果。 */
	void CompleteBuildingLoad(const FUniqueNetIdRepl& UserId, bool bSucceeded);
	/** 恢复持久化攻击销毁墓碑并提交过滤后的建筑世界。 */
	void RecoverPendingDestructions(const FRobotWriteSaveCallback& Callback);
	/** 完成本轮攻击销毁恢复并通知等待回调。 */
	void CompletePendingDestructionRecovery(bool bSucceeded);
	/** 顺序恢复指定玩家未完成的建筑/背包事务。 */
	void RecoverPendingTransactions(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	/** 顺序恢复指定玩家未完成的建筑维修/背包事务。 */
	void RecoverPendingRepairTransactions(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	/** 完成一笔已写入建筑状态的维修事务并清理背包回执。 */
	void FinishBuildingRepairTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	/** 回滚一笔未完成的维修事务及其背包扣除。 */
	void AbortBuildingRepairTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	/** 按当前阶段继续执行单笔建筑事务。 */
	void ProcessBuildingTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	/** 清理已提交背包收据并最终完成建筑事务。 */
	void FinishBuildingTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	/** 回滚失败的建筑创建事务。 */
	void AbortCreateBuildingTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	/** 持久化建筑事务阶段并按需进入最终完成流程。 */
	void PersistBuildingTransactionPhase(const FUniqueNetIdRepl& UserId, const FString& TransactionId, bool bFinishAfterSave, const FRobotWriteSaveCallback& Callback);
	/** 持久化已回滚事务日志的移除。 */
	void PersistAbortedBuildingTransaction(const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	/** 持久化已完成事务日志的移除。 */
	void PersistCompletedBuildingTransaction(const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	/** 延迟重试需要保持事务锁的建筑操作。 */
	bool ScheduleBuildingTransactionRetry(const FString& TransactionId,
		const FRobotWriteSaveCallback& FailureCallback, TFunction<void()> RetryOperation);
	/** 按配置次数重试建筑世界存档写入。 */
	void SaveBuildingsWithRetry(const FRobotWriteSaveCallback& Callback, int32 RemainingRetries = -1);
	/** 清空当前世界全部运行时建筑索引和 Actor。 */
	void ClearRuntimeBuildings();
	/** 为指定建筑数据创建流送 Actor。 */
	bool SpawnBuilding(UBuildingItem* Item);
	/** 销毁指定建筑数据对应的流送 Actor。 */
	bool DestroyBuilding(UBuildingItem* Item);

	/** 处理分区系统异步生成建筑 Actor 的完成结果。 */
	void OnSpawnFinished(const FGuid Guid, AActor* SpawnActor);
	/** 处理建筑 Actor 离开相关区域后的卸载。 */
	void OnActorRelevanceEnd(const FGuid Guid);
	/** 卸载父建筑时递归处理子建筑 Actor。 */
	void OnChildUnLoad(UBuildingItem* Item);

	/** 异步加载建筑和道具配置资产。 */
	void LoadDataAssetAsync();
	/** 处理单个配置主资产加载完成事件。 */
	void OnDataAssetLoaded(FPrimaryAssetId AssetId);
	/** 校验建筑配置与道具 Actor 类型的对应关系。 */
	void ValidateBuildingConfigs();
	/** 根据系统建筑配置补齐尚未被玩家收回的世界建筑。 */
	void InitializeSystemBuildings();
	void OnWorldBuildingConfigLoaded(FPrimaryAssetId AssetId);
	/** 返回指定建筑道具 ID 的建筑配置。 */
	bool GetBuildingConfig(const FString& ItemId, FBuildingConfig& Config) const;
	/** 返回指定道具 ID 的通用道具配置。 */
	bool GetItemConfig(const FString& ItemId, FItemConfig& Config) const;
	/** 判断客户端预览变换是否与现有阻挡体重叠。 */
	bool Client_IsPlacementOverlapping(const FBuildingConfig& BuildingConfig, const FTransform& Transform) const;
	/** 服务端使用完整建筑索引执行权威 OccupiedBounds 重叠校验。 */
	bool IsPlacementOverlapping(const FBuildingConfig& BuildingConfig, const FTransform& Transform) const;
	/** 调用建筑类的统一放置接口；所有新专用建筑必须通过这里增加额外规则。 */
	bool CheckBuildingClassPlacement(const FString& ItemId, const FTransform& Transform,
		const FString& ParentUniqueId, FString* OutReason = nullptr) const;
	/** 把单个运行时建筑节点转换为保存数据。 */
	FBuildingData GetBuildingData(UBuildingItem* Item);
	/** 按服务器世界时间推进单个建筑的建造状态。 */
	bool CheckBuildingItemState(UBuildingItem* Item);
	/** 批量推进建筑状态并广播完成事件。 */
	void UpdateBuildingStates();
	/** 按服务器世界时间结算到期的建筑维修任务。 */
	void UpdateBuildingRepairs();
	/** 标记建筑世界数据存在尚未保存的修改。 */
	void MarkWorldDirty();
	/** 在脏数据存在时提交建筑世界存档。 */
	void SaveDirtyBuildings(const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	/** 兼容旧调用点；自动保存现由 UServerSubsystem 统一调度。 */
	void TryAutoSaveBuildings();
	/** 统一自动保存事件只同步运行态到内存对象，实际落盘由 SaveGameSubsystem 统一执行。 */
	void PrepareBuildingsForAutoSave();
	UFUNCTION()
	void OnServerAutoSave(const FUniqueNetIdRepl& UserId);
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) override;
	/** 返回建筑在父子树中的深度，循环或断链时返回最大值。 */
	int32 GetBuildingDepth(const UBuildingItem* Item) const;
	/** 不生成返还道具地递归销毁建筑树。 */
	bool DestroyBuildingTreeNoDrop(const FString& UniqueId);
	/** 判断目标建筑树是否正在执行攻击销毁。 */
	bool IsBuildingTreeBeingDestroyed(const FString& UniqueId) const;
	/** 判断目标建筑树是否存在未完成建筑事务。 */
	bool IsBuildingTreeInTransaction(const FString& UniqueId) const;
	/** 从运行时索引查找建筑节点。 */
	UBuildingItem* FindBuildingItem(const FString& UniqueId) const;
	/** 从运行时索引查找建筑所属的可写根分组。 */
	FBuildingGroup* FindBuildingGroup(const FString& UniqueId);
	/** 从运行时索引查找建筑所属的只读根分组。 */
	const FBuildingGroup* FindBuildingGroup(const FString& UniqueId) const;
	/** 返回维修道具配置的单件血量和耗时。 */
	bool GetBuildingRepairItemConfig(const FBuildingConfig& BuildingConfig, const FString& ItemId,
		float& OutRestoreHealth, int64& OutRepairSeconds) const;

private:
	/** 建筑配置数据表。 */
	UPROPERTY(Transient)
	TObjectPtr<UDataTable> BuildingDataTable;
	/** 通用道具配置数据表。 */
	UPROPERTY(Transient)
	TObjectPtr<UDataTable> ItemDataTable;
	/** 已检测出配置错误的建筑道具 ID。 */
	TSet<FString> InvalidBuildingConfigIds;

	/** 每次 Tick 允许用于流送处理的最大时间。 */
	float SpawnLimitTimePerTick = 0.01f;
	/** 异步配置加载句柄到道具资产的映射。 */
	UPROPERTY()
	TMap<FGuid, TSoftObjectPtr<class UBuildingItem>> ItemIdMap;
	/** 等待分区系统提交的建筑放置请求队列。 */
	TQueue<FPostAreaItemRequest> PostQueue;
	/** 下一个建筑唯一 ID 的递增值。 */
	UPROPERTY(Transient)
	int64 NextUniqueId = 0;
	/** 生成新的建筑唯一 ID。 */
	FString GeneratedUniqueId();
	/** 建筑根节点到根分组的运行时映射。 */
	UPROPERTY(Transient)
	TMap<FString, FBuildingGroup> BuildingMap;
	/** 建筑唯一 ID 到运行时节点的快速索引。 */
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UBuildingItem>> BuildingItemIndex;
	/** 建筑唯一 ID 到根节点 ID 的快速索引。 */
	TMap<FString, FString> BuildingRootIdIndex;
	/** 建筑世界存档是否已经初始化。 */
	bool bBuildingsInitialized = false;
	bool bWorldBuildingConfigLoaded = false;
	bool bSystemBuildingsInitialized = false;
	/** 是否正在从世界存档重建运行时建筑。 */
	bool bRestoringBuildings = false;
	/** 等待同一份建筑世界存档加载完成的玩家。 */
	TMap<FString, FUniqueNetIdRepl> PendingBuildingLoadUsers;
	/** 等待背包就绪后恢复建筑事务的玩家。 */
	TMap<FString, FUniqueNetIdRepl> PendingTransactionRecoveryUsers;
	/** 当前正在处理的建筑事务 ID。 */
	TSet<FString> ActiveBuildingTransactions;
	/** 建筑事务等待外部子系统收敛的累计重试次数。 */
	TMap<FString, int32> BuildingTransactionRetryCounts;
	/** 当前正在执行攻击销毁的建筑根 ID。 */
	TSet<FString> ActiveBuildingDestructions;
	/** 当前正在提交维修道具和建筑存档的事务。 */
	TSet<FString> ActiveBuildingRepairTransactions;
	/** 本轮正在持久化清理的攻击销毁 ID。 */
	TSet<FString> DestructionIdsInRecovery;
	/** 正在写入首次攻击销毁墓碑的建筑 ID。 */
	TSet<FString> PendingDestructionJournalWrites;
	/** 攻击销毁恢复事务是否正在写盘。 */
	bool bDestructionRecoveryInFlight = false;
	/** 等待本轮攻击销毁恢复结果的回调。 */
	TArray<FRobotWriteSaveCallback> PendingDestructionRecoveryCallbacks;
	/** 建筑世界数据是否存在尚未保存的变更。 */
	bool bWorldDirty = false;
	/** 自动保存是否正在执行。 */
	bool bAutoSaveInFlight = false;
	/** 每次建筑世界变更递增的内存修订号。 */
	uint64 WorldDataRevision = 0;
	/** 最近一次统一自动保存同步到 SaveGame 对象时对应的运行态修订号。 */
	uint64 AutoSavePreparedWorldRevision = 0;
	/** 建筑世界自动保存间隔秒数。 */
	float AutoSaveIntervalSeconds = 60.0f;
	/** 自动保存失败后的重试延迟秒数。 */
	float AutoSaveRetryDelaySeconds = 5.0f;
	/** 建筑事务单阶段写盘的最大重试次数。 */
	int32 TransactionSaveRetryCount = 3;
	/** 建筑事务写盘失败后的重试延迟秒数。 */
	float TransactionSaveRetryDelaySeconds = 0.5f;
	/** 未完成建筑事务恢复扫描间隔秒数。 */
	float TransactionRecoveryRetryIntervalSeconds = 5.0f;
	/** 上次自动保存检查的世界时间。 */
	double LastAutoSaveTime = 0.0;
	/** 上次批量更新建筑状态的世界时间。 */
	double LastBuildingStateUpdateTime = 0.0;
	/** 上次扫描攻击销毁恢复的世界时间。 */
	double LastDestructionRecoveryTime = 0.0;
	/** 客户端建筑预览请求修订号。 */
	uint64 ClientPreviewRevision = 0;
	/** 当前客户端非权威建筑预览 Actor。 */
	TWeakObjectPtr<ABaseBuilding> ActiveClientPreviewBuilding;
	/** 服务器世界首次创建的 UTC Unix 秒。 */
	int64 ServerCreatedUnixTime = 0;
	/** 前序服务器运行周期累计秒数。 */
	int64 AccumulatedServerRunSeconds = 0;
	/** 当前服务器运行周期开始时的单调时钟秒。 */
	double ServerCreatedMonotonicTime = 0.0;
};
