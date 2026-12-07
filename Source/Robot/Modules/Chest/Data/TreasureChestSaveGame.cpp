// Fill out your copyright notice in the Description page of Project Settings.

#include "TreasureChestSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"

bool UTreasureChestSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	for (const TPair<FString, FTreasureChestData>& Pair : TreasureChestMap)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.UniqueId != Pair.Key
			|| !RobotSaveDataValidation::AreItemEntriesValid(Pair.Value.ItemDatas)
			|| (Pair.Value.bDepleted && !Pair.Value.ItemDatas.IsEmpty()))
		{
			return false;
		}
	}

	TSet<FString> TransferIds;
	for (const TPair<FString, FTreasureChestTransferJournal>& Pair : PendingTransfers)
	{
		const FTreasureChestTransferJournal& Journal = Pair.Value;
		const FTreasureChestData* Chest = TreasureChestMap.Find(Pair.Key);
		const FItemData* Source = (!Journal.bDeposit && Chest && !Chest->bDepleted)
			? Chest->ItemDatas.FindByPredicate([&Journal](const FItemData& Item)
			{
				return Item.Slot == Journal.SourceSlot
					&& Item.ItemId.Equals(Journal.ItemId, ESearchCase::CaseSensitive);
			}) : nullptr;
		if (Pair.Key.IsEmpty() || Journal.ChestId != Pair.Key || !Journal.IsValid() || !Chest
			|| TransferIds.Contains(Journal.TransferId)
			|| (!Journal.bDeposit && (!Source || Source->Count < Journal.Count)))
		{
			return false;
		}
		TransferIds.Add(Journal.TransferId);
	}
	for (const TPair<FString, FTreasureChestOpenJournal>& Pair : PendingOpens)
	{
		const FTreasureChestOpenJournal& Journal = Pair.Value;
		const FTreasureChestData* Chest = TreasureChestMap.Find(Pair.Key);
		if (Pair.Key.IsEmpty() || Journal.ChestId != Pair.Key || !Journal.IsValid()
			|| !Chest || Chest->bOpened || PendingTransfers.Contains(Pair.Key)
			|| TransferIds.Contains(Journal.TransactionId))
		{
			return false;
		}
		TransferIds.Add(Journal.TransactionId);
	}
	return true;
}
