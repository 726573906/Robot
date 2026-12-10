// Fill out your copyright notice in the Description page of Project Settings.


#include "BuildingDataSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

namespace
{
	bool IsBuildingDataValid(const FBuildingData& Data)
	{
		const bool bLegacyHealth = Data.MaxHealth == -1.0f && Data.CurrentHealth == -1.0f;
		const bool bValidHealth = Data.MaxHealth >= 1.0f && Data.CurrentHealth >= 0.0f
			&& Data.CurrentHealth <= Data.MaxHealth;
		bool bValidRepairData = !Data.RepairData.bRepairing
			&& Data.RepairData.StartUnixSeconds == 0 && Data.RepairData.FinishUnixSeconds == 0
			&& Data.RepairData.PendingRestoreHealth == 0.0f && Data.RepairData.Items.IsEmpty();
		if (Data.RepairData.bRepairing)
		{
			bValidRepairData = Data.RepairData.StartUnixSeconds >= 0
				&& Data.RepairData.FinishUnixSeconds > Data.RepairData.StartUnixSeconds
				&& FMath::IsFinite(Data.RepairData.PendingRestoreHealth)
				&& Data.RepairData.PendingRestoreHealth > 0.0f
				&& !Data.RepairData.Items.IsEmpty();
			for (const FBuildingRepairItemData& RepairItem : Data.RepairData.Items)
			{
				bValidRepairData = bValidRepairData && !RepairItem.ItemId.IsEmpty()
					&& RepairItem.Count > 0 && FMath::IsFinite(RepairItem.RestoreHealth)
					&& RepairItem.RestoreHealth > 0.0f && RepairItem.RepairSeconds > 0;
			}
		}
		return !Data.UniqueId.IsEmpty() && !Data.ItemId.IsEmpty() && Data.Duration >= 0
			&& Data.BuildStartTime >= 0 && Data.BuildTime >= -1
			&& Data.ItemValue >= -1
			&& FMath::IsFinite(Data.MaxHealth) && FMath::IsFinite(Data.CurrentHealth)
			&& (bLegacyHealth || bValidHealth) && bValidRepairData
			&& RobotSaveDataValidation::IsTransformValid(Data.Transform)
			&& static_cast<uint8>(Data.State) <= static_cast<uint8>(EBuildingState::Complete);
	}
}

bool UBuildingDataSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	const bool bLegacyClock = ServerCreatedUnixTime == 0 && AccumulatedServerRunSeconds == 0;
	if (!bLegacyClock && (ServerCreatedUnixTime <= 0 || AccumulatedServerRunSeconds < 0
		|| ServerCreatedUnixTime > MAX_int64 - AccumulatedServerRunSeconds))
	{
		return false;
	}
	TSet<FString> BuildingIds;
	TSet<FString> SystemKeys;
	for (const FBuildingDatas& Group : Buildings)
	{
		if (!IsBuildingDataValid(Group.Building) || !Group.Building.ParentUniqueId.IsEmpty()
			|| BuildingIds.Contains(Group.Building.UniqueId))
		{
			return false;
		}
		BuildingIds.Add(Group.Building.UniqueId);
		if (!Group.Building.SystemBuildingKey.IsEmpty())
		{
			if (SystemKeys.Contains(Group.Building.SystemBuildingKey)) return false;
			SystemKeys.Add(Group.Building.SystemBuildingKey);
		}
		TMap<FString, FString> ParentById;
		ParentById.Add(Group.Building.UniqueId, FString());
		for (const FBuildingData& Child : Group.Children)
		{
			if (!IsBuildingDataValid(Child) || Child.ParentUniqueId.IsEmpty()
				|| Child.ParentUniqueId == Child.UniqueId || BuildingIds.Contains(Child.UniqueId)
				|| Child.OwnerUserId != Group.Building.OwnerUserId)
			{
				return false;
			}
			BuildingIds.Add(Child.UniqueId);
			if (!Child.SystemBuildingKey.IsEmpty())
			{
				if (SystemKeys.Contains(Child.SystemBuildingKey)) return false;
				SystemKeys.Add(Child.SystemBuildingKey);
			}
			ParentById.Add(Child.UniqueId, Child.ParentUniqueId);
		}
		for (const FBuildingData& Child : Group.Children)
		{
			FString CurrentId = Child.UniqueId;
			TSet<FString> VisitedIds;
			while (CurrentId != Group.Building.UniqueId)
			{
				if (VisitedIds.Contains(CurrentId))
				{
					return false;
				}
				VisitedIds.Add(CurrentId);
				const FString* ParentId = ParentById.Find(CurrentId);
				if (!ParentId || ParentId->IsEmpty())
				{
					return false;
				}
				CurrentId = *ParentId;
			}
		}
		for (const FBuildingData& Child : Group.Children)
		{
			FString CurrentId = Child.UniqueId;
			int32 Depth = 0;
			while (CurrentId != Group.Building.UniqueId)
			{
				const FString* ParentId = ParentById.Find(CurrentId);
				if (!ParentId || ++Depth > 10)
				{
					return false;
				}
				CurrentId = *ParentId;
			}
		}
	}

	for (const TPair<FString, FBuildingTransactionJournal>& Pair : PendingTransactions)
	{
		const FBuildingTransactionJournal& Journal = Pair.Value;
		const bool bValidReservedId = Journal.BuildingData.UniqueId.IsNumeric()
			&& FCString::Atoi64(*Journal.BuildingData.UniqueId) >= 0
			&& FCString::Atoi64(*Journal.BuildingData.UniqueId) < MAX_int64;
		const bool bOperationValid = Journal.Operation == EBuildingTransactionOperation::Create
			? Journal.ItemDelta == -1 : Journal.Operation == EBuildingTransactionOperation::Remove
				&& Journal.ItemDelta == 1;
		const bool bPhaseValid = Journal.Operation == EBuildingTransactionOperation::Create
			? Journal.Phase == EBuildingTransactionPhase::Prepared
				|| Journal.Phase == EBuildingTransactionPhase::InventoryCommitted
				|| Journal.Phase == EBuildingTransactionPhase::Cancelled
			: Journal.Phase == EBuildingTransactionPhase::Prepared
				|| Journal.Phase == EBuildingTransactionPhase::WorldCommitted
				|| Journal.Phase == EBuildingTransactionPhase::InventoryCommitted;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || Journal.UserId.IsEmpty() || !bValidReservedId
			|| Journal.InventorySlot < 0 || !IsBuildingDataValid(Journal.BuildingData)
			|| Journal.ItemValue < 0
			|| (Journal.BuildingData.OwnerUserId != Journal.UserId
				&& !RobotPlayerIdentity::IsValidServerPlayerId(Journal.BuildingData.OwnerUserId))
			|| !bOperationValid || !bPhaseValid)
		{
			return false;
		}
	}
	if (PendingRepairTransactions.Num() > 100000)
	{
		return false;
	}
	for (const TPair<FString, FBuildingRepairTransactionJournal>& Pair : PendingRepairTransactions)
	{
		const FBuildingRepairTransactionJournal& Journal = Pair.Value;
		const bool bValidPhase = Journal.Phase == EBuildingRepairTransactionPhase::Prepared
			|| Journal.Phase == EBuildingRepairTransactionPhase::InventoryCommitted
			|| Journal.Phase == EBuildingRepairTransactionPhase::WorldCommitted;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || Journal.UserId.IsEmpty()
			|| Journal.BuildingUniqueId.IsEmpty() || !FMath::IsFinite(Journal.OldHealth)
			|| !RobotSaveDataValidation::AreItemEntriesValid(Journal.OriginalItems)
			|| !Journal.NewRepairData.IsActive() || !bValidPhase)
		{
			return false;
		}
	}
	for (const FString& UniqueId : PendingDestroyedBuildingIds)
	{
		if (UniqueId.IsEmpty())
		{
			return false;
		}
	}
	for (const FString& Key : SuppressedSystemBuildingKeys)
	{
		if (Key.IsEmpty()) return false;
	}
	return true;
}
