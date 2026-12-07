#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Crafting/Data/CraftingData.h"
#include "CraftingSaveGame.generated.h"

USTRUCT()
struct FCraftingTransferJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransferId;
	UPROPERTY()
	FString BuildingUniqueId;
	UPROPERTY()
	int32 SourceSlot = INDEX_NONE;
	UPROPERTY()
	int32 TargetSlot = INDEX_NONE;
	UPROPERTY()
	FString ItemId;
	UPROPERTY()
	int64 Count = 0;
	UPROPERTY()
	int32 Value = 0;
	UPROPERTY()
	TMap<FGameplayTag, float> AttributeValues;
	UPROPERTY()
	FUniqueNetIdRepl PlayerUserId;
	UPROPERTY()
	bool bDeposit = false;

	bool IsValid() const
	{
		return !TransferId.IsEmpty() && !BuildingUniqueId.IsEmpty() && SourceSlot >= 0 && TargetSlot >= 0
			&& !ItemId.IsEmpty() && Count > 0 && PlayerUserId.IsValid();
	}
};

UCLASS()
class ROBOT_API UCraftingSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FString, FCraftingBuildingData> CraftingBuildings;

	UPROPERTY()
	TMap<FString, FCraftingTransferJournal> PendingTransfers;

public:
	virtual bool ValidateSaveData() const override;

	bool GetCraftingData(const FString& BuildingUniqueId, FCraftingBuildingData& OutData) const;
	void SetCraftingData(const FCraftingBuildingData& Data);
	bool RemoveCraftingData(const FString& BuildingUniqueId, FCraftingBuildingData& OutRemovedData);
	void ForEachCraftingData(const TFunction<void(const FString&, const FCraftingBuildingData&)>& Callback) const;

	bool BeginTransfer(const FCraftingTransferJournal& Journal);
	bool GetPendingTransfer(const FString& BuildingUniqueId, FCraftingTransferJournal& OutJournal) const;
	TArray<FCraftingTransferJournal> GetPendingTransfers() const;
	bool CancelPendingTransfer(const FString& BuildingUniqueId, const FString& TransferId);
	bool CommitPendingTransfer(const FString& BuildingUniqueId, const FString& TransferId,
		FCraftingBuildingData& OutUpdatedData);
	void RestoreFailedCommit(const FCraftingBuildingData& OriginalData, const FCraftingTransferJournal& Journal);
};
