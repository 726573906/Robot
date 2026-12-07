
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Items/Data/ItemDatas.h"
#include "Robot/Modules/PlayerState/Data/StorageItemDatas.h"
#include "Robot/Modules/PlayerState/Data/StorageType.h"
#include "DeathDropSaveGame.generated.h"

/** 单次玩家与世界储物容器之间的可恢复物品转移日志。 */
USTRUCT()
struct FStorageTransferJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransferId;
	UPROPERTY()
	int32 StorageId = INDEX_NONE;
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
		if (TransferId.IsEmpty() || StorageId < 0 || SourceSlot < 0 || TargetSlot < 0
			|| ItemId.IsEmpty() || Count <= 0 || !RecipientUserId.IsValid())
		{
			return false;
		}
		for (const TPair<FGameplayTag, float>& Pair : AttributeValues)
		{
			if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f) return false;
		}
		return true;
	}
};

/** 保存世界储物箱、死亡箱及其跨玩家物品转移事务。 */
UCLASS()
class ROBOT_API UDeathDropSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()
	UPROPERTY()
	TMap<int32, FStorageItemDatas> ItemDatas;
	UPROPERTY()
	FStorageTransferJournal PendingTransfer;
	UPROPERTY()
	TMap<int32, FStorageTransferJournal> PendingTransfers;

public:
	virtual bool ValidateSaveData() const override;

	TArray<FItemData> GetItemDatas(const int32 ItemId)
	{
		if (const auto ItemData = ItemDatas.Find(ItemId))
		{
			return ItemData->ItemDatas;
		}
		return {};
	}

	void SetItemDatas(FStorageItemDatas Item)
	{
		ItemDatas.Add(Item.ID, Item);
	}

	void RemoveItemDatas(const int32 ItemId)
	{
		ItemDatas.Remove(ItemId);
	}

	bool Contains(const int32 ItemId) const
	{
		return ItemDatas.Contains(ItemId);
	}

	TArray<FStorageItemDatas> GetPendingDeathDropCreations() const
	{
		TArray<FStorageItemDatas> Result;
		for (const TPair<int32, FStorageItemDatas>& Pair : ItemDatas)
		{
			if (Pair.Value.bPendingDeathInventoryCommit)
			{
				FStorageItemDatas PendingData = Pair.Value;
				PendingData.ID = Pair.Key;
				Result.Add(MoveTemp(PendingData));
			}
		}
		return Result;
	}

	TArray<FStorageItemDatas> GetPendingDeathTalentFinalizations() const
	{
		TArray<FStorageItemDatas> Result;
		for (const TPair<int32, FStorageItemDatas>& Pair : ItemDatas)
		{
			if (!Pair.Value.bPendingDeathInventoryCommit && Pair.Value.bPendingDeathTalentFinalize)
			{
				FStorageItemDatas PendingData = Pair.Value;
				PendingData.ID = Pair.Key;
				Result.Add(MoveTemp(PendingData));
			}
		}
		return Result;
	}

	bool MarkDeathDropReady(const int32 StorageId, FStorageItemDatas& OutData)
	{
		FStorageItemDatas* StorageData = ItemDatas.Find(StorageId);
		if (!StorageData || !StorageData->bPendingDeathInventoryCommit)
		{
			return false;
		}
		StorageData->bPendingDeathInventoryCommit = false;
		OutData = *StorageData;
		return true;
	}

	bool GetStorageData(const int32 StorageId, FStorageItemDatas& OutData) const
	{
		if (const FStorageItemDatas* StorageData = ItemDatas.Find(StorageId))
		{
			OutData = *StorageData;
			return true;
		}
		return false;
	}

	bool GetBuildingStorageData(const FString& BuildingUniqueId, FStorageItemDatas& OutData) const
	{
		if (BuildingUniqueId.IsEmpty())
		{
			return false;
		}
		for (const TPair<int32, FStorageItemDatas>& Pair : ItemDatas)
		{
			if (Pair.Value.BuildingUniqueId.Equals(BuildingUniqueId, ESearchCase::CaseSensitive))
			{
				OutData = Pair.Value;
				OutData.ID = Pair.Key;
				return true;
			}
		}
		return false;
	}

	bool RemoveBuildingStorageData(const FString& BuildingUniqueId, FStorageItemDatas& OutRemovedData)
	{
		if (!GetBuildingStorageData(BuildingUniqueId, OutRemovedData))
		{
			return false;
		}
		PendingTransfers.Remove(OutRemovedData.ID);
		if (PendingTransfer.StorageId == OutRemovedData.ID)
		{
			PendingTransfer = FStorageTransferJournal();
		}
		return ItemDatas.Remove(OutRemovedData.ID) > 0;
	}

	bool BeginTransfer(const FStorageTransferJournal& Journal)
	{
		if (!Journal.IsValid() || PendingTransfers.Contains(Journal.StorageId)
			|| (PendingTransfer.IsValid() && PendingTransfer.StorageId == Journal.StorageId))
		{
			return false;
		}
		const FStorageItemDatas* StorageData = ItemDatas.Find(Journal.StorageId);
		if (!StorageData || StorageData->bPendingDeathInventoryCommit
			|| StorageData->bPendingDeathTalentFinalize)
		{
			return false;
		}
		if (!Journal.bDeposit)
		{
			const FItemData* SourceItem = StorageData->ItemDatas.FindByPredicate([&Journal](const FItemData& Item)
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
		PendingTransfers.Add(Journal.StorageId, Journal);
		return true;
	}

	bool GetPendingTransfer(const int32 StorageId, FStorageTransferJournal& OutJournal) const
	{
		if (const FStorageTransferJournal* Journal = PendingTransfers.Find(StorageId))
		{
			OutJournal = *Journal;
			return Journal->IsValid();
		}
		if (PendingTransfer.IsValid() && PendingTransfer.StorageId == StorageId)
		{
			OutJournal = PendingTransfer;
			return true;
		}
		return false;
	}

	TArray<FStorageTransferJournal> GetPendingTransfers() const
	{
		TArray<FStorageTransferJournal> Result;
		PendingTransfers.GenerateValueArray(Result);
		if (PendingTransfer.IsValid() && !PendingTransfers.Contains(PendingTransfer.StorageId))
		{
			Result.Add(PendingTransfer);
		}
		return Result;
	}

	bool CancelPendingTransfer(const int32 StorageId, const FString& TransferId)
	{
		if (const FStorageTransferJournal* Journal = PendingTransfers.Find(StorageId))
		{
			return Journal->TransferId == TransferId && PendingTransfers.Remove(StorageId) > 0;
		}
		if (PendingTransfer.IsValid() && PendingTransfer.StorageId == StorageId
			&& PendingTransfer.TransferId == TransferId)
		{
			PendingTransfer = FStorageTransferJournal();
			return true;
		}
		return false;
	}

	bool CommitPendingTransfer(const int32 StorageId, const FString& TransferId,
		FStorageItemDatas& OutUpdatedStorage, bool& bOutStorageRemoved)
	{
		bOutStorageRemoved = false;
		FStorageTransferJournal Journal;
		if (!GetPendingTransfer(StorageId, Journal) || Journal.TransferId != TransferId)
		{
			return false;
		}
		FStorageItemDatas* StorageData = ItemDatas.Find(Journal.StorageId);
		if (!StorageData)
		{
			return false;
		}
		int32 ItemIndex = INDEX_NONE;
		if (!Journal.bDeposit)
		{
			ItemIndex = StorageData->ItemDatas.IndexOfByPredicate([&Journal](const FItemData& Item)
			{
				return Item.Slot == Journal.SourceSlot
					&& Item.ItemId.Equals(Journal.ItemId, ESearchCase::CaseSensitive)
					&& Item.Value == Journal.Value
					&& Item.AttributeValues.OrderIndependentCompareEqual(Journal.AttributeValues);
			});
			if (ItemIndex == INDEX_NONE || StorageData->ItemDatas[ItemIndex].Count < Journal.Count)
			{
				return false;
			}
		}

		if (Journal.bDeposit)
		{
			const int32 TargetIndex = StorageData->ItemDatas.IndexOfByPredicate([&Journal](const FItemData& Item)
			{
				return Item.Slot == Journal.TargetSlot;
			});
			if (TargetIndex != INDEX_NONE)
			{
				FItemData& TargetItem = StorageData->ItemDatas[TargetIndex];
				if (!TargetItem.ItemId.Equals(Journal.ItemId, ESearchCase::CaseSensitive)
					|| TargetItem.Value != Journal.Value
					|| !TargetItem.AttributeValues.OrderIndependentCompareEqual(Journal.AttributeValues)
					|| Journal.Count > MAX_int64 - TargetItem.Count)
				{
					return false;
				}
				TargetItem.Count += Journal.Count;
			}
			else
			{
				FItemData NewItem;
				NewItem.Slot = Journal.TargetSlot;
				NewItem.ItemId = Journal.ItemId;
				NewItem.Count = Journal.Count;
				NewItem.Value = Journal.Value;
				NewItem.AttributeValues = Journal.AttributeValues;
				StorageData->ItemDatas.Add(NewItem);
			}
			StorageData->bOpened = true;
			OutUpdatedStorage = *StorageData;
			bOutStorageRemoved = false;
			CancelPendingTransfer(Journal.StorageId, Journal.TransferId);
			return true;
		}

		FItemData& SourceItem = StorageData->ItemDatas[ItemIndex];
		SourceItem.Count -= Journal.Count;
		if (SourceItem.Count == 0)
		{
			StorageData->ItemDatas.RemoveAt(ItemIndex);
		}
		StorageData->bOpened = true;
		OutUpdatedStorage = *StorageData;
		if (StorageData->ItemDatas.IsEmpty() && StorageData->Type == UStorageType::GetDeathDropType())
		{
			ItemDatas.Remove(Journal.StorageId);
			bOutStorageRemoved = true;
		}
		CancelPendingTransfer(Journal.StorageId, Journal.TransferId);
		return true;
	}

	void RestoreFailedCommit(const FStorageItemDatas& OriginalStorage, const FStorageTransferJournal& Journal)
	{
		if (OriginalStorage.ID >= 0 && Journal.IsValid() && OriginalStorage.ID == Journal.StorageId)
		{
			ItemDatas.Add(OriginalStorage.ID, OriginalStorage);
			PendingTransfers.Add(Journal.StorageId, Journal);
		}
	}

	void ForEach(const TFunction<void(const int32 ID, const FStorageItemDatas& ItemData)>& Callback) const
	{
		const auto Items = ItemDatas;
		for (const auto& Item : Items)
		{
			Callback(Item.Key, Item.Value);
		}
	}
};
