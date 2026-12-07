// Fill out your copyright notice in the Description page of Project Settings.

#include "DeathDropSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"
#include "Robot/Modules/PlayerState/Data/StorageType.h"

namespace
{
	bool IsDefaultJournal(const FStorageTransferJournal& Journal)
	{
		return Journal.TransferId.IsEmpty() && Journal.StorageId == INDEX_NONE
			&& Journal.SourceSlot == INDEX_NONE && Journal.TargetSlot == INDEX_NONE
			&& Journal.ItemId.IsEmpty() && Journal.Count == 0 && Journal.Value == 0
			&& !Journal.RecipientUserId.IsValid() && !Journal.bDeposit;
	}

	bool HasJournalSource(const FStorageTransferJournal& Journal, const FStorageItemDatas& Storage)
	{
		if (Journal.bDeposit)
		{
			return !Storage.bPendingDeathInventoryCommit && !Storage.bPendingDeathTalentFinalize
				&& Journal.TargetSlot >= 0;
		}
		const FItemData* Source = Storage.ItemDatas.FindByPredicate([&Journal](const FItemData& Item)
		{
			return Item.Slot == Journal.SourceSlot
				&& Item.ItemId.Equals(Journal.ItemId, ESearchCase::CaseSensitive)
				&& Item.Value == Journal.Value
				&& Item.AttributeValues.OrderIndependentCompareEqual(Journal.AttributeValues);
		});
		return !Storage.bPendingDeathInventoryCommit && !Storage.bPendingDeathTalentFinalize
			&& Source && Source->Count >= Journal.Count;
	}
}

bool UDeathDropSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	TSet<FString> BuildingStorageIds;
	TSet<FString> DeathTransactionIds;
	for (const TPair<int32, FStorageItemDatas>& Pair : ItemDatas)
	{
		const FStorageItemDatas& Storage = Pair.Value;
		if (Pair.Key < 0 || Storage.ID != Pair.Key || !RobotSaveDataValidation::IsTransformValid(Storage.Transform)
			|| (Storage.Type != UStorageType::GetDeathDropType() && Storage.Type != UStorageType::GetStorageType())
			|| !RobotSaveDataValidation::AreItemEntriesValid(Storage.ItemDatas))
		{
			return false;
		}
		if (!Storage.BuildingUniqueId.IsEmpty())
		{
			if (Storage.Type != UStorageType::GetStorageType()
				|| BuildingStorageIds.Contains(Storage.BuildingUniqueId))
			{
				return false;
			}
			BuildingStorageIds.Add(Storage.BuildingUniqueId);
		}
		if (Storage.bRecyclerActive
			&& (Storage.BuildingUniqueId.IsEmpty() || Storage.RecyclerStartUnixSeconds <= 0
				|| Storage.RecyclerFinishUnixSeconds < Storage.RecyclerStartUnixSeconds))
		{
			return false;
		}
		if (!Storage.bRecyclerActive && (Storage.RecyclerStartUnixSeconds != 0
			|| Storage.RecyclerFinishUnixSeconds != 0 || Storage.RecyclerRandomSeed != 0))
		{
			return false;
		}
		if (Storage.GarbageLastEmptyInteractionUnixSeconds < 0 || Storage.GarbageEggPutUnixSeconds < 0
			|| Storage.GarbageEggTriggerCount < 0
			|| (!Storage.GarbagePileId.IsEmpty() && Storage.BuildingUniqueId.IsEmpty())
			|| (Storage.GarbagePileId.IsEmpty() && (Storage.bGarbageInitialized
				|| Storage.GarbageLastEmptyInteractionUnixSeconds != 0
				|| Storage.GarbageEggPutUnixSeconds != 0 || Storage.GarbageEggTriggerCount != 0)))
		{
			return false;
		}
		if (Storage.bPendingDeathInventoryCommit
			&& (Storage.Type != UStorageType::GetDeathDropType() || Storage.ItemDatas.IsEmpty()
				|| !Storage.DeathSourceUserId.IsValid()))
		{
			return false;
		}
		if (!Storage.DeathTransactionId.IsEmpty()
			&& (Storage.Type != UStorageType::GetDeathDropType() || !Storage.DeathSourceUserId.IsValid()))
		{
			return false;
		}
		if (!Storage.DeathTransactionId.IsEmpty())
		{
			FGuid DeathTransactionGuid;
			if (!FGuid::Parse(Storage.DeathTransactionId, DeathTransactionGuid)
				|| DeathTransactionIds.Contains(Storage.DeathTransactionId))
			{
				return false;
			}
			DeathTransactionIds.Add(Storage.DeathTransactionId);
		}
		if (Storage.bPendingDeathTalentFinalize
			&& (Storage.Type != UStorageType::GetDeathDropType()
				|| Storage.DeathTransactionId.IsEmpty() || !Storage.DeathSourceUserId.IsValid()))
		{
			return false;
		}
	}

	TSet<FString> TransferIds;
	for (const TPair<int32, FStorageTransferJournal>& Pair : PendingTransfers)
	{
		const FStorageItemDatas* Storage = ItemDatas.Find(Pair.Key);
		if (Pair.Key < 0 || Pair.Value.StorageId != Pair.Key || !Pair.Value.IsValid()
			|| TransferIds.Contains(Pair.Value.TransferId) || !Storage || !HasJournalSource(Pair.Value, *Storage))
		{
			return false;
		}
		TransferIds.Add(Pair.Value.TransferId);
	}
	if (!IsDefaultJournal(PendingTransfer))
	{
		const FStorageItemDatas* Storage = ItemDatas.Find(PendingTransfer.StorageId);
		if (!PendingTransfer.IsValid() || PendingTransfers.Contains(PendingTransfer.StorageId)
			|| TransferIds.Contains(PendingTransfer.TransferId) || !Storage || !HasJournalSource(PendingTransfer, *Storage))
		{
			return false;
		}
	}
	return true;
}
