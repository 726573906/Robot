#include "ControlConsoleBuilding.h"

#include "Engine/World.h"
#include "CollisionQueryParams.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"

namespace
{
	bool AreControlConsoleDataEqual(const FControlConsoleBuildingData& A, const FControlConsoleBuildingData& B)
	{
		if (A.Type != B.Type || A.bWorkEnabled != B.bWorkEnabled
			|| !FMath::IsNearlyEqual(A.Energy, B.Energy)
			|| !FMath::IsNearlyEqual(A.EnergyCapacity, B.EnergyCapacity)
			|| A.EnergyItemId != B.EnergyItemId
			|| !FMath::IsNearlyEqual(A.EnergyPerItem, B.EnergyPerItem)
			|| A.ProductionItemId != B.ProductionItemId
			|| A.ProductionCountPerCycle != B.ProductionCountPerCycle
			|| !FMath::IsNearlyEqual(A.ProductionIntervalSeconds, B.ProductionIntervalSeconds)
			|| !FMath::IsNearlyEqual(A.EnergyCostPerCycle, B.EnergyCostPerCycle)
			|| !FMath::IsNearlyEqual(A.ProductionElapsedSeconds, B.ProductionElapsedSeconds)
			|| A.StorageSlotCount != B.StorageSlotCount || A.StoredItems.Num() != B.StoredItems.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < A.StoredItems.Num(); ++Index)
		{
			const FItemData& Left = A.StoredItems[Index];
			const FItemData& Right = B.StoredItems[Index];
			if (Left.Slot != Right.Slot || Left.ItemId != Right.ItemId || Left.Count != Right.Count
				|| Left.Value != Right.Value
				|| !Left.AttributeValues.OrderIndependentCompareEqual(Right.AttributeValues))
			{
				return false;
			}
		}
		return true;
	}
}

AControlConsoleBuilding::AControlConsoleBuilding()
{
	PrimaryActorTick.bCanEverTick = true;
}

void AControlConsoleBuilding::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (HasAuthority() && GetBuildingState() == EBuildingState::Complete && GetCurrentHealth() > 0.0f)
	{
		Server_TickControlConsole(DeltaSeconds);
	}
}

bool AControlConsoleBuilding::CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
	const ABaseBuilding* ParentBuilding, FString& OutReason) const
{
	if (!Super::CanPlaceBuilding(World, Transform, ParentBuilding, OutReason) || !World || ParentBuilding)
	{
		OutReason = TEXT("操控台放置位置无效。");
		return false;
	}
	const FVector Extent = ClearPlacementExtent.GetAbs();
	FCollisionObjectQueryParams ObjectTypes;
	ObjectTypes.AddObjectTypesToQuery(ECC_WorldDynamic);
	ObjectTypes.AddObjectTypesToQuery(ECC_PhysicsBody);
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(ControlConsolePlacement), false);
	if (World->OverlapAnyTestByObjectType(Transform.GetLocation(), Transform.GetRotation(), ObjectTypes,
		FCollisionShape::MakeBox(Extent * Transform.GetScale3D().GetAbs()), QueryParams))
	{
		OutReason = TEXT("操控台放置位置存在碰撞物件。");
		return false;
	}
	return true;
}

FControlConsoleBuildingData AControlConsoleBuilding::GetInitialControlConsoleData() const
{
	FControlConsoleBuildingData Data;
	Data.Type = EControlConsoleBuildingType::Console;
	return Data;
}

bool AControlConsoleBuilding::CanToggleWork() const
{
	return GetBuildingState() == EBuildingState::Complete && GetCurrentHealth() > 0.0f
		&& AreAllChildBuildingsComplete() && HasEnergyBuilding() && HasStorageBuilding()
		&& GetStoredEnergy() > 0.0f;
}

bool AControlConsoleBuilding::SetWorkEnabled(const bool bEnabled)
{
	if (!HasAuthority() || (bEnabled && !CanToggleWork())) return false;
	UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Manager) return false;
	TArray<FBuildingData> ChildData;
	if (!Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData)) return false;
	for (const FBuildingData& Child : ChildData)
	{
		FControlConsoleBuildingData ChildState = Child.ControlConsoleData;
		ChildState.bWorkEnabled = bEnabled;
		if (!Manager->SetBuildingControlConsoleData(Child.UniqueId, ChildState)) return false;
	}
	FControlConsoleBuildingData Data = GetControlConsoleBuildingData();
	Data.bWorkEnabled = bEnabled;
	SetControlConsoleData(Data);
	Manager->SetBuildingControlConsoleData(GetUniqueId(), Data);
	return true;
}

bool AControlConsoleBuilding::IsWorkEnabled() const { return GetControlConsoleBuildingData().bWorkEnabled; }

float AControlConsoleBuilding::GetStoredEnergy() const
{
	float Energy = 0.0f;
	TArray<FBuildingData> ChildData;
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (Manager && Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData))
	{
		for (const FBuildingData& Child : ChildData)
		{
			if (Child.ControlConsoleData.Type == EControlConsoleBuildingType::Energy)
				Energy += FMath::Max(0.0f, Child.ControlConsoleData.Energy);
		}
	}
	return Energy;
}

float AControlConsoleBuilding::GetEnergyCapacity() const
{
	float Capacity = 0.0f;
	TArray<FBuildingData> ChildData;
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (Manager && Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData))
	{
		for (const FBuildingData& Child : ChildData)
		{
			if (Child.ControlConsoleData.Type == EControlConsoleBuildingType::Energy)
				Capacity += FMath::Max(0.0f, Child.ControlConsoleData.EnergyCapacity);
		}
	}
	return Capacity;
}

bool AControlConsoleBuilding::HasEnergyBuilding() const { return GetEnergyCapacity() > 0.0f; }

bool AControlConsoleBuilding::HasStorageBuilding() const
{
	TArray<FBuildingData> ChildData;
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Manager || !Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData)) return false;
	for (const FBuildingData& Child : ChildData)
		if (Child.ControlConsoleData.Type == EControlConsoleBuildingType::Storage) return true;
	return false;
}

bool AControlConsoleBuilding::AreAllChildBuildingsComplete() const
{
	TArray<FBuildingData> ChildData;
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Manager || !Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData) || ChildData.IsEmpty()) return false;
	for (const FBuildingData& Child : ChildData)
		if (Child.State != EBuildingState::Complete || Child.CurrentHealth <= 0.0f) return false;
	return true;
}

TArray<FItemData> AControlConsoleBuilding::GetStoredItems() const
{
	TArray<FItemData> Result;
	TArray<FBuildingData> ChildData;
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Manager || !Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData)) return Result;
	for (const FBuildingData& Child : ChildData)
	{
		if (Child.ControlConsoleData.Type != EControlConsoleBuildingType::Storage) continue;
		for (const FItemData& Item : Child.ControlConsoleData.StoredItems)
		{
			if (FItemData* Existing = Result.FindByPredicate([&Item](const FItemData& Candidate)
			{
				return Candidate.ItemId == Item.ItemId;
			}))
			{
				Existing->Count += Item.Count;
			}
			else
			{
				Result.Add(Item);
			}
		}
	}
	return Result;
}

int32 AControlConsoleBuilding::GetStorageSlotCapacity() const
{
	int32 Capacity = 0;
	TArray<FBuildingData> ChildData;
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (Manager && Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData))
	{
		for (const FBuildingData& Child : ChildData)
			if (Child.ControlConsoleData.Type == EControlConsoleBuildingType::Storage)
				Capacity += FMath::Max(0, Child.ControlConsoleData.StorageSlotCount);
	}
	return Capacity;
}

bool AControlConsoleBuilding::Server_PutStoredItem(ARobotPlayerState* PlayerState, const int32 InventorySlot,
	const int64 Count)
{
	if (!HasAuthority() || !IsValid(PlayerState) || InventorySlot < 0 || Count <= 0) return false;
	UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Inventory || !Manager) return false;
	const FItemData* InventoryItem = Inventory->ItemDatas.ItemDatas.FindByPredicate([InventorySlot](const FItemData& Item)
	{
		return Item.Slot == InventorySlot;
	});
	if (!InventoryItem || InventoryItem->Count < Count || InventoryItem->ItemId.IsEmpty()) return false;
	const FItemData ItemToStore = *InventoryItem;
	TArray<FBuildingData> ChildData;
	if (!Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData)) return false;
	for (const FBuildingData& Child : ChildData)
	{
		if (Child.ControlConsoleData.Type != EControlConsoleBuildingType::Storage) continue;
		FBuildingData Updated = Child;
		FItemData* Existing = Updated.ControlConsoleData.StoredItems.FindByPredicate([&ItemToStore](const FItemData& Item)
		{
			return Item.ItemId == ItemToStore.ItemId;
		});
		if (!Existing && Updated.ControlConsoleData.StoredItems.Num() >= Updated.ControlConsoleData.StorageSlotCount) continue;
		if (!Inventory->Server_ApplyItemChangeNoSave(InventorySlot, ItemToStore.ItemId, -Count, ItemToStore.Value)) return false;
		if (Existing)
		{
			Existing->Count += Count;
		}
		else
		{
			FItemData& NewItem = Updated.ControlConsoleData.StoredItems.AddDefaulted_GetRef();
			NewItem.Slot = Updated.ControlConsoleData.StoredItems.Num() - 1;
			NewItem.ItemId = ItemToStore.ItemId;
			NewItem.Count = Count;
			NewItem.Value = ItemToStore.Value;
			NewItem.AttributeValues = ItemToStore.AttributeValues;
		}
		if (!Manager->SetBuildingControlConsoleData(Child.UniqueId, Updated.ControlConsoleData))
		{
			Inventory->Server_ApplyItemChangeNoSave(InventorySlot, ItemToStore.ItemId, Count, ItemToStore.Value);
			return false;
		}
		return true;
	}
	return false;
}

bool AControlConsoleBuilding::Server_TakeStoredItem(ARobotPlayerState* PlayerState, const FString& ItemId,
	const int64 Count)
{
	if (!HasAuthority() || !IsValid(PlayerState) || ItemId.IsEmpty() || Count <= 0) return false;
	UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Inventory || !Manager) return false;
	TArray<FBuildingData> ChildData;
	if (!Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData)) return false;
	for (const FBuildingData& Child : ChildData)
	{
		if (Child.ControlConsoleData.Type != EControlConsoleBuildingType::Storage) continue;
		for (const FItemData& Stored : Child.ControlConsoleData.StoredItems)
		{
			if (Stored.ItemId != ItemId || Stored.Count < Count) continue;
			int64 ReceiveCount = 0;
			int32 ReceiveSlot = INDEX_NONE;
			if (!Inventory->Server_CheckSlot(ItemId, Count, ReceiveCount, ReceiveSlot) || ReceiveCount != Count) return false;
			if (!Inventory->Server_ApplyItemChangeNoSave(ReceiveSlot, ItemId, Count, Stored.Value)) return false;
			FBuildingData Updated = Child;
			for (FItemData& UpdatedItem : Updated.ControlConsoleData.StoredItems)
			{
				if (UpdatedItem.Slot == Stored.Slot && UpdatedItem.ItemId == ItemId)
				{
					UpdatedItem.Count -= Count;
					if (UpdatedItem.Count <= 0) Updated.ControlConsoleData.StoredItems.RemoveAll(
						[&Stored](const FItemData& Candidate) { return Candidate.Slot == Stored.Slot; });
					break;
				}
			}
			if (!Manager->SetBuildingControlConsoleData(Child.UniqueId, Updated.ControlConsoleData))
			{
				Inventory->Server_ApplyItemChangeNoSave(ReceiveSlot, ItemId, -Count, Stored.Value);
				return false;
			}
			return true;
		}
	}
	return false;
}

bool AControlConsoleBuilding::Server_SubmitEnergyItem(ARobotPlayerState* PlayerState, const int32 InventorySlot,
	const int64 Count)
{
	if (!HasAuthority() || !IsValid(PlayerState) || Count <= 0) return false;
	UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Inventory || !Manager) return false;
	TArray<FBuildingData> ChildData;
	if (!Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData)) return false;
	int64 Remaining = Count;
	for (const FBuildingData& Child : ChildData)
	{
		const FControlConsoleBuildingData& EnergyData = Child.ControlConsoleData;
		if (EnergyData.Type != EControlConsoleBuildingType::Energy || EnergyData.EnergyItemId.IsEmpty()) continue;
		const float FreeEnergy = FMath::Max(0.0f, EnergyData.EnergyCapacity - EnergyData.Energy);
		const int64 AcceptedCount = FMath::Min(Remaining, static_cast<int64>(FMath::FloorToInt(
			FreeEnergy / FMath::Max(0.001f, EnergyData.EnergyPerItem))));
		if (AcceptedCount <= 0) continue;
		int64 ValidatedChange = 0;
		int32 ValidatedSlot = INDEX_NONE;
		if (InventorySlot < 0 || !Inventory->Server_CheckSlot(EnergyData.EnergyItemId, -AcceptedCount,
			ValidatedChange, ValidatedSlot, InventorySlot) || ValidatedSlot != InventorySlot
			|| !Inventory->Server_ApplyItemChangeNoSave(InventorySlot, EnergyData.EnergyItemId, -AcceptedCount, 0))
		{
			return false;
		}
		FBuildingData Updated = Child;
		Updated.ControlConsoleData.Energy = FMath::Min(EnergyData.Energy + AcceptedCount * EnergyData.EnergyPerItem,
			EnergyData.EnergyCapacity);
		if (!Manager->SetBuildingControlConsoleData(Child.UniqueId, Updated.ControlConsoleData))
		{
			Inventory->Server_ApplyItemChangeNoSave(InventorySlot, EnergyData.EnergyItemId, AcceptedCount, 0);
			return false;
		}
		Remaining -= AcceptedCount;
		if (Remaining <= 0) break;
	}
	return Remaining < Count;
}

bool AControlConsoleBuilding::CanPlaceChildBuilding(const FString& ItemId, const FTransform& Transform,
	const FString& OwnerUserId) const
{
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	return Manager && Manager->CheckCreateBuilding(ItemId, Transform, GetUniqueId(), OwnerUserId);
}

bool AControlConsoleBuilding::CanDismantleChildBuilding(const FString& ChildUniqueId, const FString& OwnerUserId) const
{
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	FBuildingData ChildData;
	int32 ItemValue = 0;
	return Manager && Manager->GetBuildingDataByUniqueId(ChildUniqueId, ChildData, ItemValue)
		&& ChildData.ParentUniqueId == GetUniqueId()
		&& Manager->CheckRemoveBuilding(ChildUniqueId, OwnerUserId);
}

bool AControlConsoleBuilding::CanRepairChildBuilding(const FString& ChildUniqueId,
	const TArray<FBuildingRepairItemRequest>& Requests) const
{
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	FBuildingData ChildData;
	int32 ItemValue = 0;
	ABaseBuilding* ChildActor = Manager ? Manager->GetBuildingActorByUniqueId(ChildUniqueId) : nullptr;
	return Manager && Manager->GetBuildingDataByUniqueId(ChildUniqueId, ChildData, ItemValue)
		&& ChildData.ParentUniqueId == GetUniqueId()
		&& ChildActor && Manager->Client_CanStartBuildingRepair(ChildActor, Requests);
}

void AControlConsoleBuilding::Server_StartChildRepair(const FUniqueNetIdRepl& UserId,
	const FString& ChildUniqueId, const TArray<FBuildingRepairItemRequest>& Requests, TFunction<void(bool)> Callback)
{
	UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (Manager)
	{
		FBuildingData ChildData;
		int32 ItemValue = 0;
		if (Manager->GetBuildingDataByUniqueId(ChildUniqueId, ChildData, ItemValue)
			&& ChildData.ParentUniqueId == GetUniqueId())
		{
			if (ABaseBuilding* ChildActor = Manager->GetBuildingActorByUniqueId(ChildUniqueId))
			{
				Manager->Server_StartBuildingRepair(UserId, ChildActor, Requests, MoveTemp(Callback));
				return;
			}
		}
	}
	if (Callback) Callback(false);
}

void AControlConsoleBuilding::Server_DismantleChild(const FUniqueNetIdRepl& UserId,
	const FString& ChildUniqueId, const int32 InventorySlot, TFunction<void(bool)> Callback)
{
	UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Manager || ChildUniqueId.IsEmpty() || ChildUniqueId == GetUniqueId())
	{
		if (Callback) Callback(false);
		return;
	}
	FBuildingData ChildData;
	int32 ItemValue = 0;
	if (!Manager->GetBuildingDataByUniqueId(ChildUniqueId, ChildData, ItemValue)
		|| ChildData.ParentUniqueId != GetUniqueId())
	{
		if (Callback) Callback(false);
		return;
	}
	Manager->RemoveBuildingTransactional(UserId, ChildUniqueId, InventorySlot, MoveTemp(Callback));
}

void AControlConsoleBuilding::Server_TickControlConsole(const float DeltaSeconds)
{
	if (!IsWorkEnabled() || !CanToggleWork())
	{
		if (IsWorkEnabled()) SetWorkEnabled(false);
		return;
	}
	UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Manager) return;
	TArray<FBuildingData> ChildData;
	if (!Manager->GetDirectChildBuildingData(GetUniqueId(), ChildData)) return;
	const TArray<FBuildingData> InitialChildData = ChildData;
	float AvailableEnergy = 0.0f;
	for (const FBuildingData& Energy : ChildData)
	{
		if (Energy.ControlConsoleData.Type == EControlConsoleBuildingType::Energy)
			AvailableEnergy += FMath::Max(0.0f, Energy.ControlConsoleData.Energy);
	}
	const float InitialEnergy = AvailableEnergy;
	bool bPowerExhausted = false;
	for (FBuildingData& Miner : ChildData)
	{
		if (bPowerExhausted) break;
		if (Miner.ControlConsoleData.Type != EControlConsoleBuildingType::Mining
			|| Miner.State != EBuildingState::Complete || Miner.CurrentHealth <= 0.0f
			|| Miner.ControlConsoleData.ProductionItemId.IsEmpty()) continue;
		float& RuntimeElapsed = RuntimeProductionElapsed.FindOrAdd(
			Miner.UniqueId, Miner.ControlConsoleData.ProductionElapsedSeconds);
		RuntimeElapsed += FMath::Max(0.0f, DeltaSeconds);
		const float Interval = FMath::Max(0.1f, Miner.ControlConsoleData.ProductionIntervalSeconds);
		int32 Cycles = 0;
		while (RuntimeElapsed >= Interval && Cycles++ < 8)
		{
			const float CycleCost = FMath::Max(0.0f, Miner.ControlConsoleData.EnergyCostPerCycle);
			if (AvailableEnergy < CycleCost)
			{
				bPowerExhausted = true;
				break;
			}
			AvailableEnergy -= CycleCost;
			RuntimeElapsed -= Interval;
			for (FBuildingData& Storage : ChildData)
			{
				if (Storage.ControlConsoleData.Type != EControlConsoleBuildingType::Storage) continue;
				FItemData* Existing = Storage.ControlConsoleData.StoredItems.FindByPredicate([&Miner](const FItemData& Item)
				{
					return Item.ItemId == Miner.ControlConsoleData.ProductionItemId;
				});
				if (Existing)
				{
					Existing->Count += FMath::Max<int64>(0, Miner.ControlConsoleData.ProductionCountPerCycle);
				}
				else if (Storage.ControlConsoleData.StoredItems.Num() < Storage.ControlConsoleData.StorageSlotCount)
				{
					FItemData& NewItem = Storage.ControlConsoleData.StoredItems.AddDefaulted_GetRef();
					NewItem.Slot = Storage.ControlConsoleData.StoredItems.Num() - 1;
					NewItem.ItemId = Miner.ControlConsoleData.ProductionItemId;
					NewItem.Count = FMath::Max<int64>(0, Miner.ControlConsoleData.ProductionCountPerCycle);
				}
				break;
			}
		}
		if (Cycles > 0)
		{
			Miner.ControlConsoleData.ProductionElapsedSeconds = RuntimeElapsed;
		}
	}
	const float EnergyToConsume = InitialEnergy - AvailableEnergy;
	float RemainingEnergyToConsume = EnergyToConsume;
	for (FBuildingData& Energy : ChildData)
	{
		if (Energy.ControlConsoleData.Type != EControlConsoleBuildingType::Energy) continue;
		const float Consumed = FMath::Min(Energy.ControlConsoleData.Energy, RemainingEnergyToConsume);
		Energy.ControlConsoleData.Energy -= Consumed;
		RemainingEnergyToConsume -= Consumed;
	}
	for (int32 Index = 0; Index < ChildData.Num(); ++Index)
	{
		const FBuildingData& Child = ChildData[Index];
		const FControlConsoleBuildingData& Previous = InitialChildData[Index].ControlConsoleData;
		if (Child.ControlConsoleData.Type != EControlConsoleBuildingType::None
			&& !AreControlConsoleDataEqual(Previous, Child.ControlConsoleData))
		{
			Manager->SetBuildingControlConsoleData(Child.UniqueId, Child.ControlConsoleData);
		}
	}
	if (bPowerExhausted)
	{
		SetWorkEnabled(false);
	}
}


