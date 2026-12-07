// Fill out your copyright notice in the Description page of Project Settings.

#include "TalentTreeSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"

bool UTalentTreeSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}

	TSet<FGameplayTag> Nodes;
	for (const FRobotTalentPermissionAttribute& Attribute : PermissionPool.Attributes)
	{
		if (!Attribute.Node.IsValid() || Attribute.Level < 0 || Nodes.Contains(Attribute.Node))
		{
			return false;
		}
		Nodes.Add(Attribute.Node);
	}
	for (const TPair<FGameplayTag, float>& Pair : XAttribute)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}

	for (const TPair<FString, FTalentTreeTransactionJournal>& Pair : PendingTransactions)
	{
		const FTalentTreeTransactionJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || !Journal.Node.IsValid()
			|| Journal.TargetLevel < 0
			|| static_cast<uint8>(Journal.Phase) > static_cast<uint8>(ETalentTreeTransactionPhase::InventoryCommitted))
		{
			return false;
		}
		for (const FIdCount& Cost : Journal.Costs)
		{
			if (Cost.Id.IsEmpty() || Cost.Count <= 0)
			{
				return false;
			}
		}
	}
	if (!RobotSaveDataValidation::AreItemEntriesValid(PendingDeathDropItems)
		&& !PendingDeathDropItems.IsEmpty())
	{
		return false;
	}
	if (!bDeathResetPending && !PendingDeathDropItems.IsEmpty())
	{
		return false;
	}
	if (!bDeathResetPending && !PendingDeathTransactionId.IsEmpty())
	{
		return false;
	}
	if (bDeathResetPending && !FinalizedDeathTransactionId.IsEmpty())
	{
		return false;
	}
	if (!FinalizedDeathTransactionId.IsEmpty()
		&& (bDeathResetPending || !PendingDeathTransactionId.IsEmpty() || !PendingDeathDropItems.IsEmpty()))
	{
		return false;
	}
	FGuid PendingDeathGuid;
	FGuid FinalizedDeathGuid;
	if ((!PendingDeathTransactionId.IsEmpty()
			&& !FGuid::Parse(PendingDeathTransactionId, PendingDeathGuid))
		|| (!FinalizedDeathTransactionId.IsEmpty()
			&& !FGuid::Parse(FinalizedDeathTransactionId, FinalizedDeathGuid)))
	{
		return false;
	}
	return true;
}

