#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Data/CraftingRecipeConfig.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "CraftingSubsystem.generated.h"

class ARobotPlayerState;
class UCraftingComponent;
class UCraftingConfigDataAsset;
class UCraftingSaveGame;
class UCoreRepairComponent;
class UPlayerAttributeRepairComponent;
struct FCraftingBuildingData;
struct FCraftingTransferJournal;
struct FCraftingProcessMaterial;
struct FCraftingProcessData;
struct FItemData;

/** 建筑合成子功能的世界共享状态与跨背包事务协调器。 */
UCLASS()
class ROBOT_API UCraftingSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	/** 注册已获得建筑唯一 ID 的服务器合成组件。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** 解除事件、定时器和运行时集合。 */
	virtual void Deinitialize() override;

	/** 注册服务器合成组件并恢复其世界存档状态。 */
	void RegisterCraftingComponent(UCraftingComponent* Component);
	/** Actor 流送卸载时解除运行时组件引用。 */
	void UnregisterCraftingComponent(UCraftingComponent* Component);
	/** 把当前组件容器和任务状态写回世界存档。 */
	void Server_SaveComponentSnapshot(UCraftingComponent* Component);

	/** 服务器启动普通配方合成。 */
	bool Server_StartCrafting(UCraftingComponent* Component, ARobotPlayerState* PlayerState, const FString& RecipeId);
	/** 服务器取消当前普通合成。 */
	bool Server_CancelCrafting(UCraftingComponent* Component, ARobotPlayerState* PlayerState);
	/** 服务器从共享容器取出道具。 */
	bool Server_TakeItem(UCraftingComponent* Component, ARobotPlayerState* PlayerState, int32 Slot, int64 Count);
	/** 服务器从玩家背包向共享容器放入道具。 */
	bool Server_PutItem(UCraftingComponent* Component, ARobotPlayerState* PlayerState, int32 InventorySlot, int32 CraftingSlot, int64 Count);
	/** 服务器启动核心道具维修。 */
	bool Server_StartCoreRepair(UCoreRepairComponent* Component, ARobotPlayerState* PlayerState, int32 CoreSlot);
	/** 服务器启动玩家当前属性维修。 */
	bool Server_StartPlayerAttributeRepair(UPlayerAttributeRepairComponent* Component, ARobotPlayerState* PlayerState, FGameplayTag Attribute, int64 MaterialCount);

	/** 客户端预检查普通合成材料和容器空间。 */
	bool Client_CanStartCrafting(const UCraftingComponent* Component, const FString& RecipeId) const;
	/** 客户端预检查核心维修输入。 */
	bool Client_CanStartCoreRepair(const UCoreRepairComponent* Component, int32 CoreSlot) const;
	/** 客户端预检查玩家属性维修输入。 */
	bool Client_CanStartPlayerAttributeRepair(const UPlayerAttributeRepairComponent* Component, const ARobotPlayerState* PlayerState, FGameplayTag Attribute, int64 MaterialCount) const;
	/** 判断道具是否可作为指定组件的输入。 */
	bool IsInputItemAllowed(const UCraftingComponent* Component, const FItemData& Item) const;
	/** 判断玩家属性维修事务是否仍需要保留幂等回执。 */
	bool IsPlayerAttributeRepairTransactionPending(const FString& TransactionId) const;
	/** 获取并校验指定分组内的单个配方。 */
	bool GetRecipeConfig(const FString& RecipeId, FName Group, FCraftingRecipeConfig& OutRecipe) const;
	/** 获取指定分组内的全部有效配方。 */
	void GetRecipesForGroup(FName Group, TArray<FCraftingRecipeConfig>& OutRecipes) const;

	/** 检查建筑合成容器是否允许普通拆卸。 */
	bool Server_CheckBuildingCraftingRemoval(const FString& BuildingUniqueId, bool& bOutContainsItems, bool& bOutBusy) const;
	/** 删除建筑合成状态；强制摧毁时允许丢弃容器内容。 */
	bool Server_RemoveBuildingCrafting(const FString& BuildingUniqueId, bool bDiscardItems);

protected:
	/** 世界共享存档使用世界命名空间，玩家存档仍使用玩家键。 */
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	/** 根据传入身份选择世界级或玩家级存档作用域。 */
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	/** 返回世界合成存档槽名称。 */
	virtual FString GetSlotName() const override;
	/** 返回世界合成存档类型。 */
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	/** 创建新的世界合成存档对象。 */
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	/** 注册世界合成存档参与者和服务器生命周期事件。 */
	void BindServer(FSubsystemCollectionBase& Collection);
	/** 首名玩家进入世界时加载共享合成存档。 */
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	/** 玩家退出流程中提交共享合成存档。 */
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	/** 向全部等待玩家报告共享存档加载结果。 */
	void CompletePendingLoads(bool bSucceeded);

	/** 初始化全部已经注册的合成组件。 */
	void InitializeRegisteredComponents();
	/** 从世界存档初始化单个合成组件。 */
	void InitializeComponent(UCraftingComponent* Component);
	/** 定时检查并结算到期任务。 */
	void CheckCompletedCrafting();
	/** 结算指定建筑的到期任务。 */
	void CompleteCrafting(const FString& BuildingUniqueId);
	/** 结算核心维修并保留核心实例属性。 */
	void CompleteCoreRepair(const FCraftingBuildingData& OriginalData);
	/** 结算玩家当前属性维修。 */
	void CompletePlayerAttributeRepair(const FCraftingBuildingData& OriginalData);
	/** 原子提交指定建筑的新合成状态。 */
	void CommitCraftingData(const FCraftingBuildingData& OriginalData, const FCraftingBuildingData& UpdatedData, const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());

	/** 完成一次共享容器与玩家背包之间的转移事务。 */
	void FinishTransfer(UCraftingComponent* Component, const FCraftingTransferJournal& Journal);
	/** 恢复服务器中断前未完成的容器转移事务。 */
	void RecoverPendingTransfers();
	/** 接收者存档暂时不可读时延迟重试转移恢复。 */
	void SchedulePendingTransferRecovery();
	/** 持久化被摧毁建筑的合成状态删除结果。 */
	void SaveRemovedCraftingDataWithRetry(const FString& BuildingUniqueId, bool bWaitForPlayerRepairReceipt);
	/** 玩家属性已经落盘后清理被摧毁建筑的维修回执。 */
	void TryFinalizeDiscardedPlayerRepair(const FString& BuildingUniqueId, const FUniqueNetIdRepl& UserId, const FString& TransactionId);

	/** 校验全局配方资产和需求固定的配方分组。 */
	bool ValidateGlobalConfiguration(FString& OutError) const;
	/** 校验配方及其材料、产物是否存在于物品配置。 */
	bool IsRecipeValid(const FCraftingRecipeConfig& Recipe) const;
	/** 检查容器是否具备配方全部材料。 */
	bool HasRecipeMaterials(const TArray<FItemData>& Items, const FCraftingRecipeConfig& Recipe) const;
	/** 在临时容器快照中扣除材料并放入产物。 */
	bool ApplyRecipe(TArray<FItemData>& Items, int32 InventorySize, const FCraftingRecipeConfig& Recipe) const;
	/** 判断道具实例是否为指定分组允许的材料。 */
	bool IsAllowedMaterial(FName Group, const FString& ItemId, int32 Value) const;
	/** 检查维修任务锁定的全部材料是否仍然存在。 */
	static bool HasProcessMaterials(const TArray<FItemData>& Items, const TArray<FCraftingProcessMaterial>& Materials);
	/** 从容器快照扣除维修任务锁定材料。 */
	static bool ApplyProcessMaterials(TArray<FItemData>& Items, const TArray<FCraftingProcessMaterial>& Materials);
	/** 把核心维修结果写回原核心槽并扣除材料。 */
	bool ApplyCoreRepairResult(TArray<FItemData>& Items, int32 InventorySize, const FCraftingProcessData& Process) const;
	/** 获取已经由全局数据资产系统加载的合成配置资产。 */
	UCraftingConfigDataAsset* GetCraftingConfigDataAsset();

	/** 建筑唯一 ID 到当前已流送合成组件的映射。 */
	TMap<FString, TWeakObjectPtr<UCraftingComponent>> RegisteredComponents;
	/** 建筑唯一 ID 或世界存档尚未就绪的待注册组件。 */
	TSet<TWeakObjectPtr<UCraftingComponent>> PendingRegistrationComponents;
	/** 等待同一份世界合成存档加载完成的玩家。 */
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	/** 等待组件初始化提交完成的建筑 ID。 */
	TSet<FString> PendingCraftingInitializationIds;
	/** 正在提交世界合成状态的建筑 ID。 */
	TSet<FString> CommittingCraftingIds;
	/** 已被摧毁且等待事务清理的建筑 ID。 */
	TSet<FString> DiscardedCraftingIds;
	/** 正在提交玩家属性维修结果的建筑 ID。 */
	TSet<FString> ApplyingPlayerRepairIds;
	/** 已经持久化删除、等待玩家维修回执完成的建筑 ID。 */
	TSet<FString> PersistedRemovedCraftingIds;
	/** 到期任务检查定时器。 */
	FTimerHandle CompletionTimer;
	/** 转移恢复重试定时器。 */
	FTimerHandle PendingTransferRecoveryTimer;
	/** 是否已经输出过本次全局配方配置检查结果。 */
	bool bGlobalConfigurationReported = false;
	/** 世界合成存档是否正在执行首次异步加载。 */
	bool bWorldLoadInProgress = false;
	/** 世界合成存档是否已经可用。 */
	bool bWorldSaveReady = false;
};
