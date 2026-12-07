// Fill out your copyright notice in the Description page of Project Settings.


#include "MechanicalCoreSaveGame.h"


namespace
{
	bool AreCoreAttributesValid(const FMechanicalCoreData& Core)
	{
		if (Core.XAttribute.IsEmpty()) return false;
		for (const TPair<FGameplayTag, float>& Pair : Core.XAttribute)
		{
			if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
			{
				return false;
			}
		}
		return true;
	}
}

bool UMechanicalCoreSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	if (PendingDeathDropId < INDEX_NONE || (PendingDeathDropId == INDEX_NONE && bPendingDeathDropUsesWorldSave))
	{
		return false;
	}
	TSet<int32> Slots;
	for (const FMechanicalCoreData& Core : EquippedCores)
	{
		if (Core.MechanicalCoreCfgId.IsEmpty() || Core.SlotIndex < 0 || !AreCoreAttributesValid(Core)
			|| Slots.Contains(Core.SlotIndex))
		{
			return false;
		}
		Slots.Add(Core.SlotIndex);
	}
	for (const TPair<FString, FMechanicalCoreTransactionJournal>& Pair : PendingTransactions)
	{
		const FMechanicalCoreTransactionJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key
			|| Journal.CoreData.MechanicalCoreCfgId.IsEmpty() || Journal.CoreData.SlotIndex < 0
			|| !AreCoreAttributesValid(Journal.CoreData)
			|| Journal.InventoryItemId.IsEmpty() || Journal.InventoryItemDelta == 0
			|| Journal.InventorySlot < INDEX_NONE
			|| Journal.InventoryItemDelta == MIN_int64
			|| static_cast<uint8>(Journal.Operation) > static_cast<uint8>(EMechanicalCoreTransactionOperation::Repair)
			|| static_cast<uint8>(Journal.Phase) > static_cast<uint8>(EMechanicalCoreTransactionPhase::InventoryCommitted))
		{
			return false;
		}
		if ((Journal.Operation == EMechanicalCoreTransactionOperation::Equip
				&& (Journal.InventoryItemDelta != -1 || Journal.InventorySlot < 0))
			|| (Journal.Operation == EMechanicalCoreTransactionOperation::Unequip
				&& (Journal.InventoryItemDelta != 1 || Journal.InventorySlot < 0
					|| Journal.InventoryAttributeValues.IsEmpty()))
			|| (Journal.Operation == EMechanicalCoreTransactionOperation::Repair
				&& (Journal.InventoryItemDelta >= 0 || Journal.InventorySlot != INDEX_NONE
					|| !Journal.InventoryAttributeValues.IsEmpty())))
		{
			return false;
		}
	}
	return true;
}
