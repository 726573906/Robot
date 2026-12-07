
#pragma once

#include "CoreMinimal.h"
#include "Data/ItemDatas.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "Robot/Modules/PlayerState/Data/StorageItemDatas.h"
#include "InventoryComponent.generated.h"


struct FItemDatas;
struct FRareConfig;
struct FItemTypeConfig;
struct FItemConfig;
struct FItemData;
class UItemDefine;
class ARobotPlayerState;
class ARobotGameState;
class UItemConfigDataAsset;

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UInventoryComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnItemsInit);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnInventorySizeChanged, int32, InventorySize);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnInventoryLoadChanged, float, CurrentWeight,
		float, CarryCapacity, float, MoveSpeedMultiplier);

	/** 客户端完成背包初始化时广播。 */
	UPROPERTY(BlueprintAssignable)
	FOnItemsInit OnItemsInit;

	/** 背包有效格子数变化时广播；基础容量加天赋加成。 */
	UPROPERTY(BlueprintAssignable, Category="Inventory")
	FOnInventorySizeChanged OnInventorySizeChanged;
	UPROPERTY(BlueprintAssignable, Category="Inventory|Load")
	FOnInventoryLoadChanged OnInventoryLoadChanged;

	UPROPERTY(ReplicatedUsing=OnRep_ItemDatas)
	FItemDatas ItemDatas;

protected:
	UPROPERTY()
	TMap<int32, UItemDefine*> ClientAllItemMap;

	UPROPERTY(ReplicatedUsing=OnRep_InventorySize, BlueprintReadOnly, Category="Inventory")
	int32 InventorySize = 30;
	UPROPERTY(ReplicatedUsing=OnRep_InventoryLoad, BlueprintReadOnly, Category="Inventory|Load")
	float CurrentWeight = 0.0f;
	UPROPERTY(ReplicatedUsing=OnRep_InventoryLoad, BlueprintReadOnly, Category="Inventory|Load")
	float CarryCapacity = 0.0f;
	UPROPERTY(ReplicatedUsing=OnRep_InventoryLoad, BlueprintReadOnly, Category="Inventory|Load")
	float LoadMoveSpeedMultiplier = 1.0f;
	static constexpr int32 BaseInventorySize = 30;

	void Server_ApplyItemChange(const FUniqueNetIdRepl& UserId, int32 Slot, const FString& ItemId,
		int64 Count, int32 NewValue);

	UFUNCTION(Client, Reliable)
	void Client_InitItems();

public:
	void Server_InitItem(const TArray<FItemData>& ServiceItems);
	void Server_ClearItem(const FUniqueNetIdRepl& UserId);
	void Server_GetItems(TArray<FItemData>& ServiceItems);

	void Server_AddItem(const FUniqueNetIdRepl& UserId, const int32 Slot, const FString& ItemId, const int64 Count, const int32 NewValue);

	void Server_RemoveItem(const FUniqueNetIdRepl& UserId, const int32 Slot, const FString& ItemId, const int64 Count);
	bool Server_ExchangeItems(const FUniqueNetIdRepl& UserId, const FString& CostItemId, int64 CostCount,
		const FString& RewardItemId, int64 RewardCount, int32 RewardValue);
	bool Server_ExchangeItemsNoSave(const FString& CostItemId, int64 CostCount,
		const FString& RewardItemId, int64 RewardCount, int32 RewardValue);
	bool Server_ApplyItemChangeNoSave(int32 Slot, const FString& ItemId, int64 Count, int32 NewValue);
	bool Server_ApplyItemChangeNoSave(const FItemData& Change);
	bool Server_ApplyItemTotalChangeNoSave(const FString& ItemId, int64 Count, int32 NewValue);
	bool Server_ConsumeItemNoSave(const FString& ItemId, int64 Count);
	int64 Server_GetItemCount(const FString& ItemId) const;
	bool Server_CheckSlot(const FString& ItemId, const int64 ChangeCount, int64& OutChangeCount, int32& OutSlot, const int32 Slot = -1);
	UFUNCTION(Client, Reliable)
	void Client_OnItemInfo(int32 Slot, const FString& ItemId, int64 NewCount, int64 ChangeCount, int32 NewValue);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnItemInfoChanged, FString, ItemId, int64, ChangeCount);

	/** 单次物品数量变化同步完成时广播。 */
	UPROPERTY(BlueprintAssignable)
	FOnItemInfoChanged OnItemInfoChanged;
	bool Server_CheckSlotForItem(const FString& ItemId, int32 ItemValue, int64 ChangeCount, int64& OutChangeCount,
		int32& OutSlot, int32 Slot = -1);
	bool Server_CheckSlotForItem(const FItemData& ItemData, int64 ChangeCount, int64& OutChangeCount,
		int32& OutSlot, int32 Slot = -1);
	UFUNCTION(BlueprintPure, Category="Inventory")
	int32 GetInventorySize() const { return InventorySize; }
	int32 Server_GetInventorySize() const { return InventorySize; }
	/** 服务器根据玩家属性重算背包容量；不会截断已有高位槽位。 */
	virtual bool Server_RebuildInventorySize();
	/** 道具、核心或天赋变化时重建一次负重快照。 */
	bool Server_RebuildCarryState();
	UFUNCTION(BlueprintPure, Category="Inventory|Load")
	float GetCurrentWeight() const { return CurrentWeight; }
	UFUNCTION(BlueprintPure, Category="Inventory|Load")
	float GetCarryCapacity() const { return CarryCapacity; }
	UFUNCTION(BlueprintPure, Category="Inventory|Load")
	float GetLoadMoveSpeedMultiplier() const { return LoadMoveSpeedMultiplier; }
	/** 客户端根据已复制背包和配置做预检查；不代替服务器校验。 */
	UFUNCTION(BlueprintPure, Category="Inventory")
	bool Client_CanReceiveItem(const FString& ItemId, int32 ItemValue, int64 Count, int32 Slot = -1) const;
	/** 客户端按完整实例状态预检查接收槽位，防止不同核心属性快照被误判为可堆叠。 */
	UFUNCTION(BlueprintPure, Category="Inventory")
	bool Client_CanReceiveItemData(const FItemData& ItemData, int64 Count, int32 Slot = -1) const;

	/** 返回客户端当前槽位到物品定义对象的只读副本。 */
	UFUNCTION(BlueprintPure)
	TMap<int32, UItemDefine*> Client_GetItems();

	virtual void ServerSaveGame(const FUniqueNetIdRepl& UserId);

private:
	UFUNCTION()
	void OnRep_ItemDatas();
	UFUNCTION()
	void OnRep_InventorySize();
	UFUNCTION()
	void OnRep_InventoryLoad();
	void RebuildClientItemCache();
	void Client_SetSlotItem(const int32 Slot, const FString& ItemId, const int64 NewCount, const int32 NewValue);
};
