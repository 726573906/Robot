
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Items//Data/ItemData.h"
#include "ItemSaveGame.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UItemSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FItemData> ItemDatas;
	UPROPERTY()
	int32 PendingDeathDropId = INDEX_NONE;
	UPROPERTY()
	bool bPendingDeathDropUsesWorldSave = false;
	UPROPERTY()
	FString PendingManualReviveTransactionId;
	UPROPERTY()
	TArray<FItemData> PendingManualReviveOriginalItems;
	UPROPERTY()
	TSet<FString> AppliedStorageTransfers;
	UPROPERTY()
	TMap<FString, int64> AppliedTransactionUnixSeconds;

public:
	virtual bool ValidateSaveData() const override;

	TArray<FItemData> GetItemDatas()
	{
		return ItemDatas;
	}

	void SetItemDatas(const TArray<FItemData>& InItemDatas)
	{
		ItemDatas = InItemDatas;
	}

	int32 GetPendingDeathDropId() const
	{
		return PendingDeathDropId;
	}

	void SetPendingDeathDropId(const int32 InId)
	{
		PendingDeathDropId = InId;
		bPendingDeathDropUsesWorldSave = false;
	}

	void SetPendingDeathDrop(const int32 InId, const bool bUsesWorldSave)
	{
		PendingDeathDropId = InId;
		bPendingDeathDropUsesWorldSave = InId != INDEX_NONE && bUsesWorldSave;
	}

	void ClearPendingDeathDrop()
	{
		PendingDeathDropId = INDEX_NONE;
		bPendingDeathDropUsesWorldSave = false;
	}

	bool GetPendingDeathDropUsesWorldSave() const
	{
		return PendingDeathDropId != INDEX_NONE && bPendingDeathDropUsesWorldSave;
	}

	const FString& GetPendingManualReviveTransactionId() const
	{
		return PendingManualReviveTransactionId;
	}

	void BeginPendingManualReviveTransaction(const FString& TransactionId,
		const TArray<FItemData>& OriginalItems)
	{
		PendingManualReviveTransactionId = TransactionId;
		PendingManualReviveOriginalItems = OriginalItems;
	}

	void ClearPendingManualReviveTransaction()
	{
		PendingManualReviveTransactionId.Reset();
		PendingManualReviveOriginalItems.Reset();
	}

	const TArray<FItemData>& GetPendingManualReviveOriginalItems() const
	{
		return PendingManualReviveOriginalItems;
	}

	bool HasAppliedStorageTransfer(const FString& TransferId) const
	{
		return !TransferId.IsEmpty() && AppliedStorageTransfers.Contains(TransferId);
	}

	void AddAppliedStorageTransfer(const FString& TransferId)
	{
		if (!TransferId.IsEmpty())
		{
			AppliedStorageTransfers.Add(TransferId);
			AppliedTransactionUnixSeconds.Add(TransferId, FDateTime::UtcNow().ToUnixTimestamp());
		}
	}

	void RemoveAppliedStorageTransfer(const FString& TransferId)
	{
		AppliedStorageTransfers.Remove(TransferId);
		AppliedTransactionUnixSeconds.Remove(TransferId);
	}

	int32 PruneFinalizedTransactions(const TSet<FString>& ActiveTransactionIds)
	{
		int32 RemovedCount = 0;
		for (auto It = AppliedStorageTransfers.CreateIterator(); It; ++It)
		{
			if (!ActiveTransactionIds.Contains(*It))
			{
				AppliedTransactionUnixSeconds.Remove(*It);
				It.RemoveCurrent();
				++RemovedCount;
			}
		}
		return RemovedCount;
	}
};
