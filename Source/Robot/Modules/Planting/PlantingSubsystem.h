#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "PlantingTypes.h"
#include "PlantingSubsystem.generated.h"

class ARobotPlayerState;
class UPlantingBuildingComponent;
class USeedHybridBuildingComponent;
class UPlantingConfigDataAsset;

using FPlantingOperationCallback = TFunction<void(EPlantingOperationResult, const FString&, int64)>;

UCLASS()
class ROBOT_API UPlantingSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void RegisterPlanter(UPlantingBuildingComponent* Component);
	void UnregisterPlanter(UPlantingBuildingComponent* Component);
	void RegisterHybridizer(USeedHybridBuildingComponent* Component);
	void UnregisterHybridizer(USeedHybridBuildingComponent* Component);
	void Server_RemoveBuildingState(const FString& BuildingUniqueId);
	bool IsBuildingWorking(const FString& BuildingUniqueId);
	void Server_Plant(ARobotPlayerState*, UPlantingBuildingComponent*, int32 InventorySlot, const FPlantingOperationCallback&);
	void Server_UseAccelerator(ARobotPlayerState*, UPlantingBuildingComponent*, int32 InventorySlot, const FPlantingOperationCallback&);
	void Server_Harvest(ARobotPlayerState*, UPlantingBuildingComponent*, int32 InventorySlot, const FPlantingOperationCallback&);
	void Server_PutHybridSeed(ARobotPlayerState*, USeedHybridBuildingComponent*, int32 InventorySlot, int32 HybridSlot, const FPlantingOperationCallback&);
	void Server_TakeHybridSeed(ARobotPlayerState*, USeedHybridBuildingComponent*, int32 HybridSlot, int32 InventorySlot, const FPlantingOperationCallback&);
	EPlantingOperationResult Server_StartHybrid(USeedHybridBuildingComponent*);
	void Server_CollectHybrid(ARobotPlayerState*, USeedHybridBuildingComponent*, int32 InventorySlot, const FPlantingOperationCallback&);
protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl&) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl&) const override;
	virtual FString GetSlotName() const override { return TEXT("Service.Planting"); }
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
private:
	UPlantingConfigDataAsset* GetConfig() const;
	int64 GetNow() const;
	void SaveWorld(const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void ApplyPlanterState(const FString& Id, const FPlantingBuildingState& State);
	void ApplyHybridState(const FString& Id, const FSeedHybridBuildingState& State);
	void ApplyTransactionWorldState(const FPlantingTransactionJournal& Journal, bool bCommitted);
	void BeginTransaction(const FUniqueNetIdRepl& UserId, FPlantingTransactionJournal Journal,
		EPlantingOperationResult SuccessResult, const FString& ResultItemId, int64 ResultCount,
		const FPlantingOperationCallback& Callback);
	void ProcessTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		EPlantingOperationResult SuccessResult, const FString& ResultItemId, int64 ResultCount,
		const FPlantingOperationCallback& Callback);
	void FinishTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		EPlantingOperationResult SuccessResult, const FString& ResultItemId, int64 ResultCount,
		const FPlantingOperationCallback& Callback);
	void RollbackPreparedTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FPlantingOperationCallback& Callback);
	void RecoverPlayerTransactions(const FUniqueNetIdRepl& UserId);
	void ScheduleTransactionRetry(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FPlantingOperationCallback& Callback = FPlantingOperationCallback());
	bool HasPendingBuildingTransaction(const FString& BuildingUniqueId) const;
	void BindServer(FSubsystemCollectionBase& Collection);
	UFUNCTION() void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION() void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION() void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);
	TMap<FString,TWeakObjectPtr<UPlantingBuildingComponent>> Planters;
	TMap<FString,TWeakObjectPtr<USeedHybridBuildingComponent>> Hybridizers;
	/** 防止多人在背包/世界异步存档窗口内重复操作同一建筑。 */
	TSet<FString> ActiveBuildingOperations;
	/** 单笔种植事务累计重试次数，用于存档持续失败时收敛并释放建筑锁。 */
	TMap<FString,int32> TransactionRetryCounts;
	TArray<TWeakObjectPtr<UPlantingBuildingComponent>> PendingPlanters;
	TArray<TWeakObjectPtr<USeedHybridBuildingComponent>> PendingHybridizers;
	TMap<FString,FUniqueNetIdRepl> PendingPlayers;
	bool bReady = false;
	bool bLoading = false;
};
