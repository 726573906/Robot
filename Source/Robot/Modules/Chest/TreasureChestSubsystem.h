
#pragma once

#include "CoreMinimal.h"
#include "Data/TreasureChestSaveGame.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "TreasureChestSubsystem.generated.h"

class ARobotPlayerState;
class UItemConfigDataAsset;
class UContainerConfigDataAsset;
class UTreasureChestComponent;

/**
 * 
 */
UCLASS()
class ROBOT_API UTreasureChestSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void RegisterChest(UTreasureChestComponent* TreasureChest);
	void UnregisterChest(UTreasureChestComponent* TreasureChest);
	void GetTreasureRandomItems(UTreasureChestComponent* TreasureChest, TArray<FItemData>& Items);
	void SetChestData(const FTreasureChestData& TreasureChestData,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool GetChestData(const FString& UniqueId, FTreasureChestData& OutData);
	/** 删除动态尸体/容器的奖励存档；有进行中的事务时拒绝删除。 */
	bool Server_RemoveChest(const FString& UniqueId);
	bool Server_TakeItem(UTreasureChestComponent* TreasureChest, ARobotPlayerState* Picker, int32 Slot, int64 Count);
	bool Server_OpenChest(UTreasureChestComponent* TreasureChest, ARobotPlayerState* Picker,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool BeginRewardReadLock(const FString& ChestId);
	void CompleteRewardRead(const FString& ChestId, const FUniqueNetIdRepl& UserId,
		const FRobotWriteSaveCallback& Callback);
	void EndRewardReadLock(const FString& ChestId);
	bool IsRewardReadLocked(const FString& ChestId) const;
	float GetRewardReadSecondsByItemId(const FString& ItemId);
	bool Server_PutItem(UTreasureChestComponent* TreasureChest, ARobotPlayerState* Picker,
		int32 InventorySlot, int32 StorageSlot, int64 Count);

protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) override;

private:
	void BindServer(FSubsystemCollectionBase& Collection);
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerAutoSave(const FUniqueNetIdRepl& UserId);
	void MarkWorldDirty();

	void InitializeChest(UTreasureChestComponent* TreasureChest);
	void PersistInitialChest(UTreasureChestComponent* TreasureChest, const FTreasureChestData& ChestData);
	/** 清除某个宝箱初始落盘的重试计数与定时器。 */
	void ClearInitialChestPersistRetry(const FString& ChestId);
	void InitializeRegisteredChests();
	void FinishTransfer(UTreasureChestComponent* TreasureChest, const FTreasureChestTransferJournal& Journal);
	void RecoverPendingTransfers();
	void FinishOpen(UTreasureChestComponent* TreasureChest, const FTreasureChestOpenJournal& Journal,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void CancelOpen(const FTreasureChestOpenJournal& Journal,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void RecoverPendingOpens();
	void SchedulePendingOpenRecovery();
	void SchedulePendingTransferRecovery();
	void CompletePendingLoads(bool bSucceeded);
	void GetRandomItems(FName Type, int32 MinItems, int32 MaxItems, int32 RareValue, TArray<FItemData>& Items);
	UItemConfigDataAsset* GetItemConfigDataAsset();
	UContainerConfigDataAsset* GetContainerConfigDataAsset();

	TMap<FString, TWeakObjectPtr<UTreasureChestComponent>> RegisteredChests;
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	TSet<FString> CommittingChestIds;
	TSet<FString> RewardReadLockedChestIds;
	TMap<FString, FString> RewardReadAuthorizedUsers;
	FTimerHandle PendingOpenRecoveryTimer;
	FTimerHandle PendingTransferRecoveryTimer;
	/** 初始宝箱落盘有界重试：按 ChestId 记录已失败次数与对应定时器。 */
	TMap<FString, int32> InitialChestPersistRetryCounts;
	TMap<FString, FTimerHandle> InitialChestPersistRetryTimers;
	bool bWorldLoadInProgress = false;
	bool bWorldSaveReady = false;
	bool bWorldDirty = false;
};
