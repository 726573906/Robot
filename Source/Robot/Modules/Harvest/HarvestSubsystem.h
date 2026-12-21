#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "HarvestSubsystem.generated.h"

UCLASS()
class ROBOT_API UHarvestSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	bool CanConsumeResource(const FString& ResourceInstanceId, const FString& RewardKey,
		int32 MaxUses, int64 RespawnSeconds);
	void ConsumeResourceTransactional(const FUniqueNetIdRepl& UserId, const FString& ResourceInstanceId,
		const FString& RewardKey, int32 MaxUses, int64 RespawnSeconds, const FString& RewardItemId,
		int64 RewardCount, int32 RewardValue, int32 TargetSlot, const FRobotWriteSaveCallback& Callback);

protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) override;

private:
	static FString MakeResourceKey(const FString& ResourceInstanceId, const FString& RewardKey);
	bool RefreshResourceState(const FString& ResourceKey, int32 MaxUses, int64 RespawnSeconds);
	void CompletePlayerLoad(const FUniqueNetIdRepl& UserId, bool bSucceeded);
	void TryCompletePendingLoads();
	void RecoverPlayerTransactions(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void ProcessTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void FinishTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void RollbackPreparedTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void ScheduleTransactionRetry(const FUniqueNetIdRepl& UserId, const FString& TransactionId);
	void BindServer(FSubsystemCollectionBase& Collection);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerAutoSave(const FUniqueNetIdRepl& UserId);
	void MarkWorldDirty();

	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	TSet<FString> ActiveResourceTransactions;
	TSet<FString> RecoveringUsers;
	FTimerHandle PendingLoadTimer;
	bool bWorldLoadInProgress = false;
	bool bWorldSaveReady = false;
	bool bWorldDirty = false;
};
