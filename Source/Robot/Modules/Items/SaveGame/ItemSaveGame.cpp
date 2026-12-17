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
		if (TransactionId.IsEmpty() || !AppliedTransactionUnixSeconds.Contains(TransactionId)
			|| !AppliedTransactionSequences.Contains(TransactionId)
			|| !AppliedTransactionDeltas.Contains(TransactionId))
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
	if (LastAppliedTransactionSequence < 0)
	{
		return false;
	}
	TSet<int64> UsedSequences;
	for (const TPair<FString, int64>& Pair : AppliedTransactionSequences)
	{
		if (Pair.Key.IsEmpty() || Pair.Value <= 0 || Pair.Value > LastAppliedTransactionSequence
			|| !AppliedStorageTransfers.Contains(Pair.Key) || UsedSequences.Contains(Pair.Value))
		{
			return false;
		}
		UsedSequences.Add(Pair.Value);
	}
	for (const TPair<FString, FAppliedInventoryDelta>& Pair : AppliedTransactionDeltas)
	{
		if (Pair.Key.IsEmpty() || !AppliedStorageTransfers.Contains(Pair.Key))
		{
			return false;
		}
		// 增量允许负数与同槽多条记录（整槽替换），因此不能使用 AreItemEntriesValid。
		for (const FItemData& Change : Pair.Value.Changes)
		{
			if (Change.Slot < 0 || Change.ItemId.IsEmpty() || Change.Count == 0
				|| Change.Count == MIN_int64)
			{
				return false;
			}
			for (const TPair<FGameplayTag, float>& Attribute : Change.AttributeValues)
			{
				if (!Attribute.Key.IsValid() || !FMath::IsFinite(Attribute.Value) || Attribute.Value < 0.0f)
				{
					return false;
				}
			}
		}
	}
	for (const TPair<FString, FString>& Pair : AppliedTransactionSignatures)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.IsEmpty() || !AppliedStorageTransfers.Contains(Pair.Key))
		{
			return false;
		}
	}
	for (const TPair<FString, FRecoveryItemTransactionJournal>& Pair : PendingRecoveryItemTransactions)
	{
		const FRecoveryItemTransactionJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || !Journal.TargetUserId.IsValid()
			|| !RobotSaveDataValidation::AreItemEntriesValid(Journal.OriginalItems))
		{
			return false;
		}
	}
	return true;
}

