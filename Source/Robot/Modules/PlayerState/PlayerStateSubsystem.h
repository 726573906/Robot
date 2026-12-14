
#pragma once

#include "CoreMinimal.h"
#include "Data/StorageDataAsset.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "SaveGame/DeathDropSaveGame.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "PlayerStateSubsystem.generated.h"

struct FItemDatas;
struct FItemData;
struct FStorageTransferJournal;
class UBaseStorageComponent;
class AStorageActor;
/** 管理死亡掉落、世界储物箱及跨存档事务恢复的服务器子系统。 */
UCLASS()
class ROBOT_API UPlayerStateSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly)
	void Server_PlayerDeathDrop(ARobotPlayerState* PlayerState, const FTransform& DeathTransform);
	void Server_PlayerDeathDropWithCallback(const FUniqueNetIdRepl& UserId, ARobotPlayerState* PlayerState,
		const FTransform& DeathTransform,
		const TFunction<void(bool, bool)>& Callback,
		const TArray<FItemData>& AdditionalDropItems = TArray<FItemData>(),
		const FString& DeathTransactionId = FString());
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly,
		meta=(DeprecatedFunction, DeprecationMessage="普通储物箱已改为建筑，请使用 BuildingComponent.Req_CreateBuilding"))
	void Server_PlayerStorage(const FTransform& StorageTransform);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Storage")
	bool Server_CommitStorageTake(UBaseStorageComponent* StorageComponent, ARobotPlayerState* Picker,
		int32 Slot, int64 Count);
	/** 自动逐件读条完成后的取物；跳过距离复检和读条锁，复用原事务。 */
	bool Server_CommitStorageTakeForRewardRead(UBaseStorageComponent* StorageComponent,
		ARobotPlayerState* Picker, int32 Slot, int64 Count,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool BeginRewardReadLock(UBaseStorageComponent* StorageComponent);
	void EndRewardReadLock(UBaseStorageComponent* StorageComponent);
	void EndRewardReadLockByKey(const FString& LockKey);
	bool IsRewardReadLocked(UBaseStorageComponent* StorageComponent) const;
	FString GetRewardReadLockKey(const UBaseStorageComponent* StorageComponent) const;
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Storage")
	bool Server_CommitStorageOpen(UBaseStorageComponent* StorageComponent, ARobotPlayerState* Picker);
	bool Server_CommitStorageOpenWithCallback(UBaseStorageComponent* StorageComponent, ARobotPlayerState* Picker,
		const FRobotWriteSaveCallback& Callback);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Storage")
	bool Server_CommitStoragePut(UBaseStorageComponent* StorageComponent, ARobotPlayerState* Picker,
		int32 InventorySlot, int32 StorageSlot, int64 Count);
	/** 对世界建筑仓库执行互斥、落盘、失败回滚的原子快照更新。 */
	bool Server_UpdateBuildingStorage(UBaseStorageComponent* StorageComponent,
		TFunction<bool(FStorageItemDatas&)> Mutator,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	/** 以玩家 + PetId 为仓库键初始化背包宠物仓库，复用标准仓库事务与恢复机制。 */
	bool Server_InitializePetStorage(UBaseStorageComponent* StorageComponent,
		ARobotPlayerState* OwnerPlayerState, const FString& PetId);

	void SetItemDatas(const FUniqueNetIdRepl& UserId, FStorageItemDatas ItemDatas);
	void RemoveItemDatas(const FUniqueNetIdRepl& UserId, int32 StorageId);
	void Server_InitializeBuildingStorage(AStorageActor* StorageActor);
	bool Server_CheckBuildingStorageRemoval(const FString& BuildingUniqueId, bool& bOutContainsItems,
		bool& bOutBusy) const;
	bool Server_RemoveBuildingStorage(const FString& BuildingUniqueId, bool bDiscardItems);

private:
	UStorageDataAsset* GetStorageDataAsset();
	TArray<FItemData> GetItemDatas(const FUniqueNetIdRepl& UserId, const int32 ID);


protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

	void BindServer(FSubsystemCollectionBase& Collection);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);

	void PersistStorageData(const FUniqueNetIdRepl& UserId, const FStorageItemDatas& ItemDatas, const FRobotWriteSaveCallback& Callback);
	void Server_SpawnStorage(const FUniqueNetIdRepl& UserId, const FStorageItemDatas& ItemDatas);
	bool Server_CommitStorageTakeInternal(UBaseStorageComponent* StorageComponent, ARobotPlayerState* Picker,
		int32 Slot, int64 Count, bool bRequireAccessRange, bool bBypassRewardReadLock,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void FinishDeathDropCreation(const FUniqueNetIdRepl& WorldSaveId, int32 StorageId,
		const TFunction<void(bool, bool)>& Callback =
		TFunction<void(bool, bool)>());
	void FinalizeDeathDropTalentState(const FUniqueNetIdRepl& WorldSaveId,
		const FStorageItemDatas& DeathDropData,
		const TFunction<void(bool, bool)>& Callback);
	void RecoverPendingDeathDropCreations(const FUniqueNetIdRepl& WorldSaveId);
	void RecoverPendingDeathDropCreationSources(const FUniqueNetIdRepl& WorldSaveId,
		const FString& RuntimeKey, const FStorageItemDatas& PendingData,
		bool bInventoryLoaded, bool bMechanicalCoreLoaded);
	void FinishStorageTransfer(const FUniqueNetIdRepl& StorageSaveId, UBaseStorageComponent* StorageComponent,
		const FStorageTransferJournal& Journal,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void RecoverPendingStorageTransfer(const FUniqueNetIdRepl& StorageSaveId);
	FSoftClassPath GetStorageDropActor(const int32 Type);
	int32 StorageActorID = 0;
	int32 GetStorageActorID();
	FString GetStorageRuntimeKey(const FUniqueNetIdRepl& UserId, int32 ID) const;
	UPROPERTY()
	TMap<FString, FStorageItemDatas> DeathDropMap;
	TMap<FString, TWeakObjectPtr<AActor>> StorageActors;
	TSet<FString> PendingStorageSpawns;
	TSet<FString> RecoveringDeathDropKeys;
	TSet<FString> ActivatingDeathDropKeys;
	TSet<FString> CommittingStorageKeys;
	TSet<FString> RewardReadLockedStorageKeys;
	TSet<FString> PendingBuildingStorageIds;
	TSet<FString> DiscardedStorageRuntimeKeys;
};
