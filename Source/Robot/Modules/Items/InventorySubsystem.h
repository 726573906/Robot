
#pragma once

#include "CoreMinimal.h"
#include "Data/ItemConfigDataAsset.h"
#include "Data/ItemDefine.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "SaveGame/ItemSaveGame.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "InventorySubsystem.generated.h"

class ARobotPlayerState;

/** 负责玩家背包配置解析、权威快照持久化以及跨存档物品事务。 */
UCLASS()
class ROBOT_API UInventorySubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	TArray<FItemData> GetItemDatas(const FUniqueNetIdRepl& UserId);
	void SetItemDatas(const FUniqueNetIdRepl& UserId, const TArray<FItemData>& ItemDatas);

	UItemDefine* CreateItem(const FString& ItemId, int64 Count, int32 Value,
		const TMap<FGameplayTag, float>& AttributeValues);
	UItemDefine* CreateItem(const FString& ItemId);
	int32 GetItemMaxStack(const FString& ItemId);
	TSubclassOf<UItemDefine> GetItemDefine(const FString& ItemType);
	UItemConfigDataAsset* GetItemConfigDataAsset();
	int32 GetTotalValue(const FString& ItemId);
	void InitializePlayerInventory(ARobotPlayerState* PlayerState);
	void BeginDeathTransfer(const FUniqueNetIdRepl& UserId, int32 DeathDropId, bool bUsesWorldSave,
		const FRobotWriteSaveCallback& Callback);
	void CommitDeathTransfer(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void RollbackDeathTransfer(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void RecoverDeathTransfer(const FUniqueNetIdRepl& UserId, bool bDeathDropExists, const FRobotWriteSaveCallback& Callback);
	int32 GetPendingDeathDropId(const FUniqueNetIdRepl& UserId);
	bool GetPendingDeathDropUsesWorldSave(const FUniqueNetIdRepl& UserId);
	void BeginManualReviveTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const TArray<FItemData>& OriginalItems, const TArray<FItemData>& UpdatedItems,
		const FRobotWriteSaveCallback& Callback);
	void RollbackManualReviveTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const TArray<FItemData>& OriginalItems, const FRobotWriteSaveCallback& Callback);
	void CompleteManualReviveTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void RecoverManualReviveTransaction(const FUniqueNetIdRepl& UserId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	FString GetPendingManualReviveTransactionId(const FUniqueNetIdRepl& UserId);
	void BeginRecoveryItemTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FUniqueNetIdRepl& TargetUserId, const TArray<FItemData>& OriginalItems,
		const FRobotWriteSaveCallback& Callback);
	void CompleteRecoveryItemTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void RollbackRecoveryItemTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const TArray<FItemData>& OriginalItems,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void RecoverRecoveryItemTransactions(const FUniqueNetIdRepl& UserId);
	void RetryPendingRecoveryItemTransactions();
	/** 本地定时重试在途恢复道具付款方，避免只能靠无关玩家上线事件收敛。 */
	void ScheduleRecoveryItemRetry();
	/** 目标运行态多次加载失败后按“收益未落盘”退款，保证事务最终收敛。 */
	void RefundDeferredRecoveryItems(const FUniqueNetIdRepl& UserId);
	void ApplyInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, int32 TargetSlot,
		const FString& ItemId, int64 ItemDelta, int32 ItemValue, const FRobotWriteSaveCallback& Callback,
		bool bRequireExactValue = false);
	void ApplyInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, int32 TargetSlot,
		const FItemData& ItemChange, const FRobotWriteSaveCallback& Callback,
		bool bRequireExactState = false);
	void RollbackInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, int32 TargetSlot,
		const FString& ItemId, int64 ItemDelta, int32 ItemValue, const FRobotWriteSaveCallback& Callback);
	void FinalizeInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool HasAppliedInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId);
	bool IsInventoryLoaded(const FUniqueNetIdRepl& UserId);
	void ApplyInventoryExchangeTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FString& CostItemId, int64 CostCount, const FString& RewardItemId, int64 RewardCount,
		int32 RewardValue, const FRobotWriteSaveCallback& Callback);
	void ApplyInventoryBatchTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const TArray<FItemData>& Changes, const FRobotWriteSaveCallback& Callback);
	void RollbackInventoryBatchTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const TArray<FItemData>& OriginalItems, const FRobotWriteSaveCallback& Callback);
	void PruneFinalizedTransactionReceipts(const FUniqueNetIdRepl& UserId,
		const TSet<FString>& ActiveTransactionIds, const FRobotWriteSaveCallback& Callback);
	void ApplyStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId, int32 TargetSlot,
		const FItemData& ItemData, const FRobotWriteSaveCallback& Callback);
	bool RollbackStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId, int32 TargetSlot,
		const FItemData& ItemData);
	void FinalizeStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool HasAppliedStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId);

	bool GetItemConfigsByItemId(const FString& ItemId, FItemConfig& ItemConfig, FItemTypeConfig& ItemTypeConfig, FRareConfig& RareConfig);
	float GetRewardReadSecondsByItemId(const FString& ItemId);
protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;
private:
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	FString MakePendingTransactionKey(const FUniqueNetIdRepl& UserId, const FString& TransactionId) const;
	bool JoinPendingTransaction(const FString& PendingKey, const FString& Signature,
		const FRobotWriteSaveCallback& Callback);
	void BeginPendingTransaction(const FString& PendingKey, const FString& Signature,
		const FRobotWriteSaveCallback& Callback);
	void CompletePendingTransaction(const FString& PendingKey, bool bSucceeded);
	/** 把一组按槽位的增量施加到当前运行时背包与存档缓存；失败时恢复施加前的当前状态。 */
	bool ApplyInventorySlotDelta(const FUniqueNetIdRepl& UserId, const TArray<FItemData>& Delta);
	/** 只撤销本事务的增量并移除回执，不覆盖其他事务已成功应用的状态。 */
	bool UndoInventoryTransactionDelta(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const TArray<FItemData>& AppliedDelta);
	TMap<FString, FString> PendingTransactionSignatures;
	TMap<FString, TArray<FRobotWriteSaveCallback>> PendingTransactionCallbacks;
	TMap<FString, FUniqueNetIdRepl> DeferredRecoveryItemPayers;
	TMap<FString, int32> DeferredRecoveryItemRetryCounts;
	FTimerHandle RecoveryItemRetryTimer;

	void BindServer(FSubsystemCollectionBase& Collection);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
};
