#include "CraftingSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"
#include "Robot/Modules/Buildings/Repair/RobotRepairTags.h"

namespace
{
	/** 校验任务中保存的单个有状态物品快照。 */
	bool IsProcessItemValid(const FItemData& Item, const int32 ExpectedSlot)
	{
		const TArray<FItemData> Items{Item};
		return Item.Slot == ExpectedSlot && Item.Count == 1
			&& RobotSaveDataValidation::AreItemEntriesValid(Items);
	}

	/** 判断建筑当前容器是否仍具备任务锁定的全部普通材料。 */
	bool HasSavedProcessMaterials(const TArray<FItemData>& Items,
		const TArray<FCraftingProcessMaterial>& Materials)
	{
		for (const FCraftingProcessMaterial& Material : Materials)
		{
			int64 Available = 0;
			for (const FItemData& Item : Items)
			{
				if (Item.ItemId == Material.ItemId && Item.Value == Material.Value
					&& Item.AttributeValues.IsEmpty() && Item.Count > 0)
				{
					Available = Item.Count > MAX_int64 - Available ? MAX_int64 : Available + Item.Count;
				}
			}
			if (Available < Material.Count) return false;
		}
		return !Materials.IsEmpty();
	}

	/** 判断容器中的目标核心仍等于启动任务时锁定的实例。 */
	bool HasLockedCoreItem(const TArray<FItemData>& Items, const FItemData& SourceItem)
	{
		const FItemData* Current = Items.FindByPredicate([&SourceItem](const FItemData& Item)
		{
			return Item.Slot == SourceItem.Slot;
		});
		return Current && Current->ItemId == SourceItem.ItemId && Current->Count == SourceItem.Count
			&& Current->Value == SourceItem.Value
			&& Current->AttributeValues.OrderIndependentCompareEqual(SourceItem.AttributeValues);
	}
}

bool UCraftingSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	for (const TPair<FString, FCraftingBuildingData>& Pair : CraftingBuildings)
	{
		const FCraftingBuildingData& Data = Pair.Value;
		if (Pair.Key.IsEmpty() || Data.BuildingUniqueId != Pair.Key || Data.CraftingGroup.IsNone()
			|| Data.InventorySize <= 0 || Data.InventorySize > 1000
			|| !RobotSaveDataValidation::AreItemEntriesValid(Data.ItemDatas))
		{
			return false;
		}
		for (const FItemData& Item : Data.ItemDatas)
		{
			if (Item.Slot >= Data.InventorySize)
			{
				return false;
			}
		}
		if (Data.Process.IsActive())
		{
			if (Data.Process.FinishUnixSeconds < Data.Process.StartUnixSeconds)
			{
				return false;
			}
		}
		else if (!Data.Process.IsEmpty())
		{
			return false;
		}
		if (Data.Process.IsActive())
		{
			if (Data.Process.Materials.Num() > 256)
			{
				return false;
			}
			TSet<FString> MaterialKeys;
			for (const FCraftingProcessMaterial& Material : Data.Process.Materials)
			{
				const FString Key = FString::Printf(TEXT("%s|%d"), *Material.ItemId, Material.Value);
				if (!Material.IsValid() || MaterialKeys.Contains(Key)) return false;
				MaterialKeys.Add(Key);
			}
			if (!FMath::IsFinite(Data.Process.RestoreAmount) || Data.Process.RestoreAmount < 0.0f)
			{
				return false;
			}
			FGuid ParsedTransaction;
			if (!Data.Process.ProcessType.IsValid())
			{
				if (Data.Process.RecipeId.IsEmpty() || Data.Process.InitiatorUserId.IsValid()
					|| Data.Process.TargetSlot != INDEX_NONE || Data.Process.TargetAttribute.IsValid()
					|| !FMath::IsNearlyZero(Data.Process.RestoreAmount)
					|| !Data.Process.Materials.IsEmpty() || !Data.Process.SourceItem.ItemId.IsEmpty()
					|| !Data.Process.ResultItem.ItemId.IsEmpty() || !Data.Process.TransactionId.IsEmpty())
				{
					return false;
				}
			}
			else if (!RobotRepairTags::IsRepairType(Data.Process.ProcessType)
				|| !Data.Process.RecipeId.IsEmpty()
				|| !FGuid::Parse(Data.Process.TransactionId, ParsedTransaction)
				|| !Data.Process.InitiatorUserId.IsValid() || Data.Process.Materials.IsEmpty())
			{
				return false;
			}
			else if (Data.Process.ProcessType == RobotRepairTags::RepairType_CoreItem)
			{
				if (Data.Process.TargetSlot < 0 || Data.Process.TargetSlot >= Data.InventorySize
					|| Data.Process.TargetAttribute.IsValid()
					|| !FMath::IsNearlyZero(Data.Process.RestoreAmount)
					|| !IsProcessItemValid(Data.Process.SourceItem, Data.Process.TargetSlot)
					|| !IsProcessItemValid(Data.Process.ResultItem, Data.Process.TargetSlot)
					|| Data.Process.SourceItem.ItemId != Data.Process.ResultItem.ItemId
					|| (Data.Process.SourceItem.Value == Data.Process.ResultItem.Value
						&& Data.Process.SourceItem.AttributeValues.OrderIndependentCompareEqual(
							Data.Process.ResultItem.AttributeValues))
					|| !HasLockedCoreItem(Data.ItemDatas, Data.Process.SourceItem)
					|| !HasSavedProcessMaterials(Data.ItemDatas, Data.Process.Materials))
				{
					return false;
				}
			}
			else if (Data.Process.TargetSlot != INDEX_NONE || !Data.Process.TargetAttribute.IsValid()
				|| Data.Process.RestoreAmount <= 0.0f || !Data.Process.SourceItem.ItemId.IsEmpty()
				|| !Data.Process.ResultItem.ItemId.IsEmpty()
				|| !HasSavedProcessMaterials(Data.ItemDatas, Data.Process.Materials))
			{
				return false;
			}
		}
	}

	TSet<FString> TransferIds;
	for (const TPair<FString, FCraftingTransferJournal>& Pair : PendingTransfers)
	{
		const FCraftingTransferJournal& Journal = Pair.Value;
		const FCraftingBuildingData* Data = CraftingBuildings.Find(Pair.Key);
		const int32 CraftingSlot = Journal.bDeposit ? Journal.TargetSlot : Journal.SourceSlot;
		const FItemData* Source = (!Journal.bDeposit && Data)
			? Data->ItemDatas.FindByPredicate([&Journal](const FItemData& Item)
			{
				return Item.Slot == Journal.SourceSlot
					&& Item.ItemId.Equals(Journal.ItemId, ESearchCase::CaseSensitive)
					&& Item.Value == Journal.Value
					&& Item.AttributeValues.OrderIndependentCompareEqual(Journal.AttributeValues);
			}) : nullptr;
		if (Pair.Key.IsEmpty() || Journal.BuildingUniqueId != Pair.Key || !Journal.IsValid() || !Data
			|| TransferIds.Contains(Journal.TransferId)
			|| Data->Process.ProcessType.IsValid()
			|| CraftingSlot < 0 || CraftingSlot >= Data->InventorySize
			|| (!Journal.bDeposit && (!Source || Source->Count < Journal.Count)))
		{
			return false;
		}
		for (const TPair<FGameplayTag, float>& AttributeValue : Journal.AttributeValues)
		{
			if (!AttributeValue.Key.IsValid()
				|| !FMath::IsFinite(AttributeValue.Value) || AttributeValue.Value < 0.0f)
			{
				return false;
			}
		}
		TransferIds.Add(Journal.TransferId);
	}
	return true;
}

bool UCraftingSaveGame::GetCraftingData(const FString& BuildingUniqueId, FCraftingBuildingData& OutData) const
{
	if (const FCraftingBuildingData* Data = CraftingBuildings.Find(BuildingUniqueId))
	{
		OutData = *Data;
		return true;
	}
	return false;
}

void UCraftingSaveGame::SetCraftingData(const FCraftingBuildingData& Data)
{
	if (!Data.BuildingUniqueId.IsEmpty())
	{
		CraftingBuildings.Add(Data.BuildingUniqueId, Data);
	}
}

bool UCraftingSaveGame::RemoveCraftingData(const FString& BuildingUniqueId, FCraftingBuildingData& OutRemovedData)
{
	if (!GetCraftingData(BuildingUniqueId, OutRemovedData))
	{
		return false;
	}
	PendingTransfers.Remove(BuildingUniqueId);
	return CraftingBuildings.Remove(BuildingUniqueId) > 0;
}

void UCraftingSaveGame::ForEachCraftingData(
	const TFunction<void(const FString&, const FCraftingBuildingData&)>& Callback) const
{
	if (!Callback)
	{
		return;
	}
	for (const TPair<FString, FCraftingBuildingData>& Pair : CraftingBuildings)
	{
		Callback(Pair.Key, Pair.Value);
	}
}

bool UCraftingSaveGame::BeginTransfer(const FCraftingTransferJournal& Journal)
{
	if (!Journal.IsValid() || PendingTransfers.Contains(Journal.BuildingUniqueId)
		|| !CraftingBuildings.Contains(Journal.BuildingUniqueId))
	{
		return false;
	}
	if (!Journal.bDeposit)
	{
		const FCraftingBuildingData* Data = CraftingBuildings.Find(Journal.BuildingUniqueId);
		const FItemData* Source = Data ? Data->ItemDatas.FindByPredicate([&Journal](const FItemData& Item)
		{
			return Item.Slot == Journal.SourceSlot
				&& Item.ItemId.Equals(Journal.ItemId, ESearchCase::CaseSensitive)
				&& Item.Value == Journal.Value
				&& Item.AttributeValues.OrderIndependentCompareEqual(Journal.AttributeValues);
		}) : nullptr;
		if (!Source || Source->Count < Journal.Count)
		{
			return false;
		}
	}
	PendingTransfers.Add(Journal.BuildingUniqueId, Journal);
	return true;
}

bool UCraftingSaveGame::GetPendingTransfer(const FString& BuildingUniqueId,
	FCraftingTransferJournal& OutJournal) const
{
	if (const FCraftingTransferJournal* Journal = PendingTransfers.Find(BuildingUniqueId))
	{
		OutJournal = *Journal;
		return Journal->IsValid();
	}
	return false;
}

TArray<FCraftingTransferJournal> UCraftingSaveGame::GetPendingTransfers() const
{
	TArray<FCraftingTransferJournal> Result;
	PendingTransfers.GenerateValueArray(Result);
	return Result;
}

bool UCraftingSaveGame::CancelPendingTransfer(const FString& BuildingUniqueId, const FString& TransferId)
{
	const FCraftingTransferJournal* Journal = PendingTransfers.Find(BuildingUniqueId);
	return Journal && Journal->TransferId == TransferId && PendingTransfers.Remove(BuildingUniqueId) > 0;
}

bool UCraftingSaveGame::CommitPendingTransfer(const FString& BuildingUniqueId, const FString& TransferId,
	FCraftingBuildingData& OutUpdatedData)
{
	const FCraftingTransferJournal* Journal = PendingTransfers.Find(BuildingUniqueId);
	FCraftingBuildingData* Data = CraftingBuildings.Find(BuildingUniqueId);
	if (!Journal || Journal->TransferId != TransferId || !Data)
	{
		return false;
	}
	if (Journal->bDeposit)
	{
		const int32 TargetIndex = Data->ItemDatas.IndexOfByPredicate([Journal](const FItemData& Item)
		{
			return Item.Slot == Journal->TargetSlot;
		});
		if (TargetIndex != INDEX_NONE)
		{
			FItemData& Target = Data->ItemDatas[TargetIndex];
			if (!Target.ItemId.Equals(Journal->ItemId, ESearchCase::CaseSensitive)
				|| Target.Value != Journal->Value
				|| !Target.AttributeValues.OrderIndependentCompareEqual(Journal->AttributeValues)
				|| Journal->Count > MAX_int64 - Target.Count)
			{
				return false;
			}
			Target.Count += Journal->Count;
		}
		else
		{
			FItemData NewItem;
			NewItem.Slot = Journal->TargetSlot;
			NewItem.ItemId = Journal->ItemId;
			NewItem.Count = Journal->Count;
			NewItem.Value = Journal->Value;
			NewItem.AttributeValues = Journal->AttributeValues;
			Data->ItemDatas.Add(NewItem);
		}
	}
	else
	{
		const int32 SourceIndex = Data->ItemDatas.IndexOfByPredicate([Journal](const FItemData& Item)
		{
			return Item.Slot == Journal->SourceSlot
				&& Item.ItemId.Equals(Journal->ItemId, ESearchCase::CaseSensitive)
				&& Item.Value == Journal->Value
				&& Item.AttributeValues.OrderIndependentCompareEqual(Journal->AttributeValues);
		});
		if (SourceIndex == INDEX_NONE || Data->ItemDatas[SourceIndex].Count < Journal->Count)
		{
			return false;
		}
		Data->ItemDatas[SourceIndex].Count -= Journal->Count;
		if (Data->ItemDatas[SourceIndex].Count == 0)
		{
			Data->ItemDatas.RemoveAt(SourceIndex);
		}
	}
	OutUpdatedData = *Data;
	PendingTransfers.Remove(BuildingUniqueId);
	return true;
}

void UCraftingSaveGame::RestoreFailedCommit(const FCraftingBuildingData& OriginalData,
	const FCraftingTransferJournal& Journal)
{
	if (!OriginalData.BuildingUniqueId.IsEmpty() && Journal.IsValid()
		&& OriginalData.BuildingUniqueId == Journal.BuildingUniqueId)
	{
		CraftingBuildings.Add(OriginalData.BuildingUniqueId, OriginalData);
		PendingTransfers.Add(Journal.BuildingUniqueId, Journal);
	}
}
