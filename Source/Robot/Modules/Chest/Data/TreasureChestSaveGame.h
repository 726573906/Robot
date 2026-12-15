
#pragma once

#include "CoreMinimal.h"
#include "TreasureChestData.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "TreasureChestSaveGame.generated.h"

USTRUCT()
struct FTreasureChestTransferJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransferId;
	UPROPERTY()
	FString ChestId;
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
	FUniqueNetIdRepl RecipientUserId;
	UPROPERTY()
	bool bDeposit = false;

	bool IsValid() const
	{
		return !TransferId.IsEmpty() && !ChestId.IsEmpty() && SourceSlot >= 0 && TargetSlot >= 0
			&& !ItemId.IsEmpty() && Count > 0 && RecipientUserId.IsValid();
	}
};

USTRUCT()
struct FTreasureChestOpenJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FString ChestId;
	UPROPERTY()
	FUniqueNetIdRepl UserId;
	UPROPERTY()
	FString ItemId;
	UPROPERTY()
	int64 Count = 0;

	bool IsValid() const
	{
		FGuid Guid;
		return FGuid::Parse(TransactionId, Guid) && !ChestId.IsEmpty() && UserId.IsValid()
			&& !ItemId.IsEmpty() && Count > 0;
	}
};

/**
 * 
 */
UCLASS()
class ROBOT_API UTreasureChestSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FString, FTreasureChestData> TreasureChestMap;
	UPROPERTY()
	TMap<FString, FTreasureChestTransferJournal> PendingTransfers;
	UPROPERTY()
	TMap<FString, FTreasureChestOpenJournal> PendingOpens;

public:
	virtual bool ValidateSaveData() const override;

	bool GetChestData(const FString& UniqueId, FTreasureChestData& OutData) const
	{
		if (const FTreasureChestData* TreasureChest = TreasureChestMap.Find(UniqueId))
		{
			OutData = *TreasureChest;
			return true;
		}
		return false;
	}

	void SetChestData(const FTreasureChestData& TreasureChestData)
	{
		if (TreasureChestData.UniqueId.IsEmpty())
		{
			return;
		}
		FTreasureChestData Updated = TreasureChestData;
		if (const FTreasureChestData* Existing = TreasureChestMap.Find(Updated.UniqueId);
			Existing && !Existing->RewardReadAuthorizedUserKey.IsEmpty()
			&& Updated.RewardReadAuthorizedUserKey.IsEmpty() && !Updated.bDepleted)
		{
			Updated.RewardReadAuthorizedUserKey = Existing->RewardReadAuthorizedUserKey;
		}
		TreasureChestMap.Add(Updated.UniqueId, Updated);
	}

	bool RemoveChestData(const FString& UniqueId)
	{
		if (UniqueId.IsEmpty()) return false;
		PendingTransfers.Remove(UniqueId);
		PendingOpens.Remove(UniqueId);
		return TreasureChestMap.Remove(UniqueId) > 0;
	}

	bool BeginTransfer(const FTreasureChestTransferJournal& Journal)
	{
		if (!Journal.IsValid() || PendingTransfers.Contains(Journal.ChestId))
		{
			return false;
		}
		const FTreasureChestData* ChestData = TreasureChestMap.Find(Journal.ChestId);
		if (!ChestData || (ChestData->bDepleted && !Journal.bDeposit))
		{
			return false;
		}
		if (!Journal.bDeposit)
		{
			const FItemData* SourceItem = ChestData->ItemDatas.FindByPredicate([&Journal](const FItemData& Item)
			{
				return Item.Slot == Journal.SourceSlot
					&& Item.ItemId.Equals(Journal.ItemId, ESearchCase::CaseSensitive)
					&& Item.Value == Journal.Value
					&& Item.AttributeValues.OrderIndependentCompareEqual(Journal.AttributeValues);
			});
			if (!SourceItem || SourceItem->Count < Journal.Count)
			{
				return false;
			}
		}
		PendingTransfers.Add(Journal.ChestId, Journal);
		return true;
	}

	bool BeginOpen(const FTreasureChestOpenJournal& Journal)
	{
		FTreasureChestData* ChestData = TreasureChestMap.Find(Journal.ChestId);
		if (!Journal.IsValid() || !ChestData || ChestData->bOpened
			|| PendingOpens.Contains(Journal.ChestId) || PendingTransfers.Contains(Journal.ChestId))
		{
			return false;
		}
		PendingOpens.Add(Journal.ChestId, Journal);
		return true;
	}

	bool GetPendingOpen(const FString& ChestId, FTreasureChestOpenJournal& OutJournal) const
	{
		if (const FTreasureChestOpenJournal* Journal = PendingOpens.Find(ChestId))
		{
			OutJournal = *Journal;
			return Journal->IsValid();
		}
		return false;
	}

	TArray<FTreasureChestOpenJournal> GetPendingOpens() const
	{
		TArray<FTreasureChestOpenJournal> Result;
		PendingOpens.GenerateValueArray(Result);
		return Result;
	}

	bool CancelPendingOpen(const FString& ChestId, const FString& TransactionId)
	{
		const FTreasureChestOpenJournal* Journal = PendingOpens.Find(ChestId);
		return Journal && Journal->TransactionId == TransactionId && PendingOpens.Remove(ChestId) > 0;
	}

	bool CommitPendingOpen(const FString& ChestId, const FString& TransactionId,
		FTreasureChestData& OutUpdatedData)
	{
		const FTreasureChestOpenJournal* Journal = PendingOpens.Find(ChestId);
		FTreasureChestData* ChestData = TreasureChestMap.Find(ChestId);
		if (!Journal || Journal->TransactionId != TransactionId || !ChestData) return false;
		ChestData->bOpened = true;
		OutUpdatedData = *ChestData;
		PendingOpens.Remove(ChestId);
		return true;
	}

	void RestoreFailedOpenCommit(const FTreasureChestData& OriginalData,
		const FTreasureChestOpenJournal& Journal)
	{
		if (!OriginalData.UniqueId.IsEmpty() && Journal.IsValid()
			&& OriginalData.UniqueId == Journal.ChestId)
		{
			TreasureChestMap.Add(OriginalData.UniqueId, OriginalData);
			PendingOpens.Add(Journal.ChestId, Journal);
		}
	}

	bool GetPendingTransfer(const FString& ChestId, FTreasureChestTransferJournal& OutJournal) const
	{
		if (const FTreasureChestTransferJournal* Journal = PendingTransfers.Find(ChestId))
		{
			OutJournal = *Journal;
			return Journal->IsValid();
		}
		return false;
	}

	TArray<FTreasureChestTransferJournal> GetPendingTransfers() const
	{
		TArray<FTreasureChestTransferJournal> Result;
		PendingTransfers.GenerateValueArray(Result);
		return Result;
	}

	bool CancelPendingTransfer(const FString& ChestId, const FString& TransferId)
	{
		const FTreasureChestTransferJournal* Journal = PendingTransfers.Find(ChestId);
		return Journal && Journal->TransferId == TransferId && PendingTransfers.Remove(ChestId) > 0;
	}

	bool CommitPendingTransfer(const FString& ChestId, const FString& TransferId, FTreasureChestData& OutUpdatedData)
	{
		const FTreasureChestTransferJournal* Journal = PendingTransfers.Find(ChestId);
		FTreasureChestData* ChestData = TreasureChestMap.Find(ChestId);
		if (!Journal || Journal->TransferId != TransferId || !ChestData
			|| (ChestData->bDepleted && !Journal->bDeposit))
		{
			return false;
		}
		if (Journal->bDeposit)
		{
			const int32 TargetIndex = ChestData->ItemDatas.IndexOfByPredicate([Journal](const FItemData& Item)
			{
				return Item.Slot == Journal->TargetSlot;
			});
			if (TargetIndex != INDEX_NONE)
			{
				FItemData& TargetItem = ChestData->ItemDatas[TargetIndex];
				if (!TargetItem.ItemId.Equals(Journal->ItemId, ESearchCase::CaseSensitive)
					|| TargetItem.Value != Journal->Value
					|| !TargetItem.AttributeValues.OrderIndependentCompareEqual(Journal->AttributeValues)
					|| Journal->Count > MAX_int64 - TargetItem.Count)
				{
					return false;
				}
				TargetItem.Count += Journal->Count;
			}
			else
			{
				FItemData NewItem;
				NewItem.Slot = Journal->TargetSlot;
				NewItem.ItemId = Journal->ItemId;
				NewItem.Count = Journal->Count;
				NewItem.Value = Journal->Value;
				NewItem.AttributeValues = Journal->AttributeValues;
				ChestData->ItemDatas.Add(NewItem);
			}
			ChestData->bDepleted = false;
			ChestData->bOpened = true;
			OutUpdatedData = *ChestData;
			PendingTransfers.Remove(ChestId);
			return true;
		}
		const int32 ItemIndex = ChestData->ItemDatas.IndexOfByPredicate([Journal](const FItemData& Item)
		{
			return Item.Slot == Journal->SourceSlot
				&& Item.ItemId.Equals(Journal->ItemId, ESearchCase::CaseSensitive);
		});
		if (ItemIndex == INDEX_NONE || ChestData->ItemDatas[ItemIndex].Count < Journal->Count)
		{
			return false;
		}
		ChestData->ItemDatas[ItemIndex].Count -= Journal->Count;
		if (ChestData->ItemDatas[ItemIndex].Count == 0)
		{
			ChestData->ItemDatas.RemoveAt(ItemIndex);
		}
		ChestData->bDepleted = ChestData->ItemDatas.IsEmpty();
		ChestData->bOpened = true;
		OutUpdatedData = *ChestData;
		PendingTransfers.Remove(ChestId);
		return true;
	}

	void RestoreFailedCommit(const FTreasureChestData& OriginalData, const FTreasureChestTransferJournal& Journal)
	{
		if (!OriginalData.UniqueId.IsEmpty() && Journal.IsValid() && OriginalData.UniqueId == Journal.ChestId)
		{
			TreasureChestMap.Add(OriginalData.UniqueId, OriginalData);
			PendingTransfers.Add(Journal.ChestId, Journal);
		}
	}
};
