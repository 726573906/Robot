
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "HarvestSaveGame.generated.h"

USTRUCT()
struct FHarvestResourceSaveData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 RemainingUses = 0;

	UPROPERTY()
	int64 RespawnAtUnixSeconds = 0;
};

UENUM()
enum class EHarvestTransactionPhase : uint8
{
	Prepared,
	InventoryCommitted
};

USTRUCT()
struct FHarvestTransactionJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FString UserKey;
	UPROPERTY()
	FString ResourceKey;
	UPROPERTY()
	FHarvestResourceSaveData PreviousResourceState;
	UPROPERTY()
	FHarvestResourceSaveData CommittedResourceState;
	UPROPERTY()
	FString RewardItemId;
	UPROPERTY()
	int64 RewardCount = 0;
	UPROPERTY()
	int32 RewardValue = 0;
	UPROPERTY()
	int32 TargetSlot = INDEX_NONE;
	UPROPERTY()
	EHarvestTransactionPhase Phase = EHarvestTransactionPhase::Prepared;
};

UCLASS()
class ROBOT_API UHarvestSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	TMap<FString, FHarvestResourceSaveData> Resources;

	UPROPERTY()
	TMap<FString, FHarvestTransactionJournal> PendingTransactions;
};
