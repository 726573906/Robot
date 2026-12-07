// Fill out your copyright notice in the Description page of Project Settings.

#include "ItemSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"

bool UItemSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || PendingDeathDropId < INDEX_NONE
		|| (PendingDeathDropId == INDEX_NONE && bPendingDeathDropUsesWorldSave)
		|| !RobotSaveDataValidation::AreItemEntriesValid(ItemDatas))
	{
		return false;
	}
	FGuid ManualReviveTransactionGuid;
	if (!PendingManualReviveTransactionId.IsEmpty()
		&& !FGuid::Parse(PendingManualReviveTransactionId, ManualReviveTransactionGuid))
	{
		return false;
	}
	if ((PendingManualReviveTransactionId.IsEmpty() && !PendingManualReviveOriginalItems.IsEmpty())
		|| !RobotSaveDataValidation::AreItemEntriesValid(PendingManualReviveOriginalItems))
	{
		return false;
	}
	for (const FString& TransactionId : AppliedStorageTransfers)
	{
		if (TransactionId.IsEmpty())
		{
			return false;
		}
	}
	for (const TPair<FString, int64>& Pair : AppliedTransactionUnixSeconds)
	{
		if (Pair.Key.IsEmpty() || Pair.Value < 0 || !AppliedStorageTransfers.Contains(Pair.Key))
		{
			return false;
		}
	}
	return true;
}

