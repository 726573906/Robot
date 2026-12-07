#pragma once

#include "CoreMinimal.h"
#include "Data/CraftingData.h"
#include "Data/CraftingRecipeConfig.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "CraftingComponent.generated.h"

class ARobotPlayerState;

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UCraftingComponent : public UInventoryComponent
{
	GENERATED_BODY()

public:
	/** 创建共享合成容器组件并设置复制默认值。 */
	UCraftingComponent();

	/** 组件开始运行时向服务器合成子系统注册。 */
	virtual void BeginPlay() override;
	/** 组件卸载时解除运行时注册。 */
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	/** 注册合成过程、同步时间和容器修订号复制字段。 */
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	/** 请求服务器保存该建筑对应的世界合成状态。 */
	virtual void ServerSaveGame(const FUniqueNetIdRepl& UserId) override;

	/** 本组件读取的配方分组名称。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Crafting|Config")
	FName CraftingGroup;

	/** 共享材料和产物容器的槽位数量。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Crafting|Config", meta=(ClampMin="1", ClampMax="1000"))
	int32 CraftingInventorySize = 30;

	/** 玩家允许操作工作台的最大距离。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Crafting|Security", meta=(ClampMin="50.0", ClampMax="1000.0"))
	float MaxAccessDistance = 300.0f;

	/** 在客户端处理 Client_IsInitialized 结果。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	bool Client_IsInitialized() const { return bInitialized; }
	/** 在客户端处理 Client_IsWithinAccessRange 结果。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	bool Client_IsWithinAccessRange(const APawn* Pawn) const;
	/** 查询或计算 IsActive。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	bool IsCrafting() const { return ReplicatedProcess.IsActive(); }
	/** 当前活动任务是否为 Tag 标识的维修任务。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	bool IsRepairing() const { return ReplicatedProcess.IsActive() && ReplicatedProcess.ProcessType.IsValid(); }
	/** 查询或计算 GetActiveRecipeId。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	FString GetActiveRecipeId() const { return ReplicatedProcess.RecipeId; }
	/** 返回当前维修任务类型；普通合成或空闲状态返回空 Tag。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	FGameplayTag GetActiveProcessType() const { return ReplicatedProcess.ProcessType; }
	/** 返回核心维修锁定的容器槽位。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	int32 GetRepairTargetSlot() const { return ReplicatedProcess.TargetSlot; }
	/** 返回玩家维修针对的属性 Tag。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	FGameplayTag GetRepairTargetAttribute() const { return ReplicatedProcess.TargetAttribute; }
	/** 返回玩家维修计时完成后计划恢复的属性值。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	float GetRepairRestoreAmount() const { return ReplicatedProcess.RestoreAmount; }
	/** 查询或计算 GetCraftingElapsedSeconds。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	int64 GetCraftingElapsedSeconds() const;
	/** 查询或计算 GetCraftingRemainingSeconds。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	int64 GetCraftingRemainingSeconds() const;
	/** 查询或计算 GetBuildingUniqueId。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	FString GetBuildingUniqueId() const;
	/** 直接读取服务器复制的共享材料/产物；不依赖世界建筑的网络 Owner。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	TArray<FItemData> GetCraftingItems() const { return ItemDatas.ItemDatas; }
	/** 查询或计算 GetAvailableRecipes。 */
	UFUNCTION(BlueprintCallable, Category="Crafting")
	void GetAvailableRecipes(TArray<FCraftingRecipeConfig>& OutRecipes) const;
	/** 校验本组件的本地配置和派生建筑配置；失败时返回可直接记录的中文原因。 */
	virtual bool ValidateConfiguration(FString& OutError) const;

	/** 返回服务器是否已经完成共享容器初始化。 */
	bool Server_IsInitialized() const;
	/** 在服务器校验玩家是否位于可交互距离内。 */
	bool Server_IsWithinAccessRange(const APawn* Pawn) const;
	/** 使用世界存档快照初始化服务器权威容器和任务状态。 */
	void Server_Init(const FCraftingBuildingData& Data);
	/** 在服务器启动普通配方合成。 */
	virtual bool Server_StartCrafting(ARobotPlayerState* PlayerState, const FString& RecipeId);
	/** 在服务器取消当前普通合成任务。 */
	bool Server_CancelCrafting(ARobotPlayerState* PlayerState);
	/** 从共享容器取出指定数量的道具。 */
	bool Server_TakeItem(ARobotPlayerState* PlayerState, int32 Slot, int64 Count);
	/** 从玩家背包向共享容器放入指定数量的道具。 */
	bool Server_PutItem(ARobotPlayerState* PlayerState, int32 InventorySlot, int32 CraftingSlot, int64 Count);

	/** 在客户端处理 Client_CanStartCrafting 结果。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	bool Client_CanStartCrafting(const FString& RecipeId) const;
	/** 客户端检查物品是否属于本组件的普通配方或维修输入。 */
	UFUNCTION(BlueprintPure, Category="Crafting")
	bool Client_IsInputItemAllowed(const FItemData& Item) const;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnCraftingProcessChanged, const FString&, RecipeId, bool, bActive);
	/** OnCraftingProcessChanged 事件委托。 */
	UPROPERTY(BlueprintAssignable, Category="Crafting")
	FOnCraftingProcessChanged OnCraftingProcessChanged;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnCraftingInventoryChanged);
	/** OnCraftingInventoryChanged 事件委托。 */
	UPROPERTY(BlueprintAssignable, Category="Crafting")
	FOnCraftingInventoryChanged OnCraftingInventoryChanged;

	/** 返回服务器使用的合法共享容器容量。 */
	int32 Server_GetCraftingInventorySize() const { return FMath::Max(1, CraftingInventorySize); }

private:
	/** 共享容器是否已经由服务器世界存档初始化。 */
	UPROPERTY(Replicated)
	bool bInitialized = false;
	/** 服务器权威的完整任务数据，包含维修事务使用的有状态道具快照。 */
	UPROPERTY()
	FCraftingProcessData Process;
	/** 面向客户端 UI 的无 Map 轻量任务复制数据。 */
	UPROPERTY(ReplicatedUsing=OnRep_Process)
	FReplicatedCraftingProcessData ReplicatedProcess;
	/** 同步时任务已经累计的秒数。 */
	UPROPERTY(Replicated)
	double ProcessElapsedAtSync = 0.0;
	/** 同步时服务器世界时间，用于客户端平滑估算任务进度。 */
	UPROPERTY(Replicated)
	double ProcessSyncServerWorldTime = 0.0;
	/** 共享容器修订号；变化时驱动客户端刷新道具列表。 */
	UPROPERTY(ReplicatedUsing=OnRep_InventoryRevision)
	uint32 InventoryRevision = 0;

	/** 任务复制数据变化时广播客户端刷新事件。 */
	UFUNCTION()
	void OnRep_Process();
	/** 容器修订号变化时广播客户端刷新事件。 */
	UFUNCTION()
	void OnRep_InventoryRevision();
};
