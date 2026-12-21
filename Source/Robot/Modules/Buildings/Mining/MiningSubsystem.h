#pragma once

#include "CoreMinimal.h"
#include "MiningTypes.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "MiningSubsystem.generated.h"

class ARobotPlayerState;
class UMiningBuildingComponent;
class UMiningSaveGame;

/** 矿种切换或矿物领取操作完成回调。 */
using FMiningOperationCallback = TFunction<void(bool bSucceeded, FName MineralType, int64 ItemCount)>;

/** 矿机的世界生产存档、矿物选择和领取事务服务。 */
UCLASS()
class ROBOT_API UMiningSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	/** 注册世界矿机存档参与者。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** 解除服务器事件并清理运行时矿机引用。 */
	virtual void Deinitialize() override;

	/** 建筑获得唯一 ID 后注册并恢复生产状态。 */
	void RegisterMiningComponent(UMiningBuildingComponent* Component);
	/** Actor 流送卸载时解除运行时引用，但保留世界存档状态。 */
	void UnregisterMiningComponent(UMiningBuildingComponent* Component);
	/** 拆除时删除计时和待产出状态；耐久已经写入返还道具实例值。 */
	void Server_RemoveMiningState(const FString& BuildingUniqueId);
	/** 切换矿物类型；有待领取产物时禁止切换。 */
	bool Server_SelectMineral(UMiningBuildingComponent* Component, FName MineralType);
	/** 将本次可领取矿物写入玩家背包并扣除对应耐久。 */
	void Server_ClaimMinerals(ARobotPlayerState* PlayerState, UMiningBuildingComponent* Component, int32 InventorySlot, const FMiningOperationCallback& Callback);
	/** 按当前时间估算待领取数量，不修改存档。 */
	int64 GetEstimatedPendingOutput(const UMiningBuildingComponent* Component) const;
	/** 待领取产物和领取事务都为空时才允许拆除矿机。 */
	bool CanDismantleMiningBuilding(const UMiningBuildingComponent* Component) const;

protected:
	/** 世界矿机存档使用当前世界命名空间。 */
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	/** 空身份选择世界级作用域，有效身份保留玩家级回退语义。 */
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	/** 返回世界矿机存档槽名称。 */
	virtual FString GetSlotName() const override;
	/** 返回世界矿机存档类型。 */
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;

private:
	/** 注册世界矿机存档参与者和玩家生命周期事件。 */
	void BindServer(FSubsystemCollectionBase& Collection);
	/** 有界重试计数递增，返回本次失败累计次数。 */
	int32 NextMiningRetryCount(const FString& Key);
	/** 清除单个流程/建筑的重试计数与定时器。 */
	void ClearMiningRetry(const FString& Key);
	/** 清除全部重试定时器与计数（Deinitialize 与新一轮登录调用）。 */
	void ClearAllMiningRetries();
	/** 向所有等待世界存档的玩家报告本参与者加载结果。 */
	void CompletePendingLoads(bool bSucceeded);
	/** 重新尝试注册世界存档加载期间到达的矿机组件。 */
	void RegisterPendingComponents();
	/** 按服务器世界运行时间把整周期产量累计到指定状态。 */
	bool RefreshAccruedOutput(UMiningBuildingComponent* Component, FMiningBuildingState& State) const;
	/** 判断指定矿机是否存在尚未恢复完成的持久化领取事务。 */
	static bool HasPendingClaimForBuilding(const UMiningSaveGame* SaveGame, const FString& BuildingUniqueId);
	/** 先把拆除标记可靠写入世界存档，成功后才允许进入最终删除阶段。 */
	void PersistPendingRemovalMarker(const FString& BuildingUniqueId);
	/** 延迟重试写入拆除标记，避免瞬时写盘失败打断清理闭环。 */
	void SchedulePendingRemovalMarkerRetry(const FString& BuildingUniqueId);
	/** 延迟重试最终删除，失败时保留完整状态和拆除标记。 */
	void SchedulePendingRemovalFinalizationRetry();
	/** 延迟重试矿机状态与权威建筑存档的清理核对。 */
	void ScheduleRemovalReconciliationRetry();
	/** 尝试清理延迟删除状态并持久化结果。 */
	void Server_TryFinalizePendingRemovals();
	/** 建筑存档全部就绪后，把已经不存在的矿机状态补入持久化删除流程。 */
	void Server_ReconcileRemovedBuildings();
	/** 在玩家背包就绪后开始恢复其全部未完成领取事务。 */
	void RecoverPendingClaims(const FUniqueNetIdRepl& UserId);
	/** 顺序恢复一笔矿物领取事务，完成后继续处理下一笔。 */
	void RecoverNextClaim(const FUniqueNetIdRepl& UserId);
	/** 首名玩家进入世界时加载世界矿机存档，后续玩家复用同一份数据。 */
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	/** 玩家退出流程中提交当前世界矿机状态。 */
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	/** 玩家背包就绪后恢复与该玩家相关的未完成领取事务。 */
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);

	/** 当前已流送并注册的矿机组件。 */
	TMap<FString, TWeakObjectPtr<UMiningBuildingComponent>> RegisteredComponents;
	/** 世界存档就绪前等待注册的组件。 */
	TSet<TWeakObjectPtr<UMiningBuildingComponent>> PendingComponents;
	/** 等待同一份世界存档加载完成的玩家。 */
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	/** 正在领取产物的建筑 ID。 */
	TSet<FString> ActiveClaims;
	/** 正在提交初始化或矿种切换状态的建筑 ID。 */
	TSet<FString> PendingStateSaveIds;
	/** 正在等待拆除标记首次可靠落盘的建筑 ID。 */
	TSet<FString> PreparingRemovalIds;
	/** 有界重试：按流程标识（或建筑 ID）记录失败次数，上限 60 次。 */
	TMap<FString, int32> RetryCounts;
	/** 有界重试：按相同键保存成员化定时器句柄，避免局部句柄无法清理。 */
	TMap<FString, FTimerHandle> RetryTimers;
	/** 最终删除存档事务是否正在写盘。 */
	bool bRemovalFinalizationInFlight = false;
	/** 世界矿机存档是否正在执行首次异步加载。 */
	bool bWorldLoadInProgress = false;
	/** 世界矿机存档是否已经可供注册、生产和事务恢复使用。 */
	bool bWorldSaveReady = false;
	/** 当前世界是否已经与权威建筑存档完成一次矿机状态清理核对。 */
	bool bWorldRemovalReconciled = false;
};
