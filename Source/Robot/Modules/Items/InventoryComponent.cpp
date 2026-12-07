// Fill out your copyright notice in the Description page of Project Settings.


#include "InventoryComponent.h"
#include "InventorySubsystem.h"
#include "Data/ItemData.h"
#include "Data/ItemDefine.h"
#include "Algo/AllOf.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/TalentTree/TalentTreeComponent.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemSettings.h"

void UInventoryComponent::BeginPlay()
{
	Super::BeginPlay();
}

void UInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UInventoryComponent, ItemDatas, COND_OwnerOnly);
	DOREPLIFETIME(UInventoryComponent, InventorySize);
	DOREPLIFETIME_CONDITION(UInventoryComponent, CurrentWeight, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UInventoryComponent, CarryCapacity, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UInventoryComponent, LoadMoveSpeedMultiplier, COND_OwnerOnly);
}

void UInventoryComponent::Server_InitItem(const TArray<FItemData>& ServiceItems)
{
	if (!HasAuthority())
	{
		return;
	}

	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UInventorySubsystem* InventorySubsystem = GameInstance ? GameInstance->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!InventorySubsystem)
	{
		UE_LOG(LogTemp, Error, TEXT("Inventory initialization failed: inventory subsystem is unavailable"));
		return;
	}

	TArray<FItemData> ValidatedItems;
	int32 HighestSavedSlot = INDEX_NONE;
	for (const FItemData& ServiceItem : ServiceItems)
	{
		HighestSavedSlot = FMath::Max(HighestSavedSlot, ServiceItem.Slot);
	}
	// 先保留存档中的高位槽，避免天赋初始化顺序导致已有物品无法恢复。
	InventorySize = FMath::Max(InventorySize, FMath::Clamp(HighestSavedSlot + 1, 0, BaseInventorySize + 10000));
	TSet<int32> OccupiedSlots;
	ValidatedItems.Reserve(FMath::Min(ServiceItems.Num(), InventorySize));
	for (const FItemData& ServiceItem : ServiceItems)
	{
		FItemConfig ItemConfig;
		FItemTypeConfig ItemTypeConfig;
		FRareConfig RareConfig;
		const bool bValidConfig = !ServiceItem.ItemId.IsEmpty()
			&& InventorySubsystem->GetItemConfigsByItemId(ServiceItem.ItemId, ItemConfig, ItemTypeConfig, RareConfig);
		const bool bValidCount = ServiceItem.Count > 0
			&& (ItemConfig.MaxStack <= 0 || ServiceItem.Count <= ItemConfig.MaxStack);
		const bool bValidSlot = ServiceItem.Slot >= 0 && ServiceItem.Slot < InventorySize
			&& !OccupiedSlots.Contains(ServiceItem.Slot);
		const bool bValidAttributes = Algo::AllOf(ServiceItem.AttributeValues,
			[](const TPair<FGameplayTag, float>& Pair)
			{
				return Pair.Key.IsValid() && FMath::IsFinite(Pair.Value) && Pair.Value >= 0.0f;
			});
		if (!bValidConfig || !bValidCount || !bValidSlot || !bValidAttributes)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("Rejected invalid saved inventory entry: Slot=%d ItemId=%s Count=%lld"),
				ServiceItem.Slot, *ServiceItem.ItemId, ServiceItem.Count);
			continue;
		}

		FItemData ValidatedItem;
		ValidatedItem.Slot = ServiceItem.Slot;
		ValidatedItem.ItemId = ServiceItem.ItemId;
		ValidatedItem.Count = ServiceItem.Count;
		ValidatedItem.Value = ServiceItem.Value;
		ValidatedItem.AttributeValues = ServiceItem.AttributeValues;
		ValidatedItems.Add(MoveTemp(ValidatedItem));
		OccupiedSlots.Add(ServiceItem.Slot);
	}

	ItemDatas.InitItems(ValidatedItems);
	Server_RebuildInventorySize();
	Server_RebuildCarryState();
	Client_InitItems();
}

bool UInventoryComponent::Server_RebuildInventorySize()
{
	if (!HasAuthority()) return false;
	int32 HighestOccupiedSlot = INDEX_NONE;
	for (const FItemData& Item : ItemDatas.ItemDatas)
	{
		HighestOccupiedSlot = FMath::Max(HighestOccupiedSlot, Item.Slot);
	}
	int32 NewSize = BaseInventorySize;
	if (const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner()))
	{
		if (const URobotTalentTreeComponent* TalentTree = PlayerState->GetTalentTreeComponent())
		{
			NewSize += FMath::Clamp(TalentTree->GetInventorySlotBonusFromTalentLevel(), 0, 10000);
		}
	}
	NewSize = FMath::Max(NewSize, HighestOccupiedSlot + 1);
	if (InventorySize == NewSize) return true;
	InventorySize = NewSize;
	OnInventorySizeChanged.Broadcast(InventorySize);
	if (AActor* OwnerActor = GetOwner()) OwnerActor->ForceNetUpdate();
	return true;
}

bool UInventoryComponent::Server_RebuildCarryState()
{
	if (!HasAuthority()) return false;
	const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner());
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	UInventorySubsystem* Inventory = GameInstance ? GameInstance->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!PlayerState || !Inventory) return false;
	double TotalWeight = 0.0;
	for (const FItemData& Item : ItemDatas.ItemDatas)
	{
		FItemConfig ItemConfig;
		FItemTypeConfig TypeConfig;
		FRareConfig RareConfig;
		if (Item.Count > 0 && Inventory->GetItemConfigsByItemId(Item.ItemId, ItemConfig, TypeConfig, RareConfig)
			&& FMath::IsFinite(ItemConfig.Weight) && ItemConfig.Weight > 0.0f)
		{
			TotalWeight += static_cast<double>(ItemConfig.Weight) * static_cast<double>(Item.Count);
		}
	}
	if (UMechanicalCoreSubsystem* Cores = GameInstance->GetSubsystem<UMechanicalCoreSubsystem>())
	{
		TotalWeight += Cores->GetEquippedCoreWeight(PlayerState->GetUniqueId());
	}
	const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
	const URobotTalentTreeComponent* TalentTree = PlayerState->GetTalentTreeComponent();
	const float NewCapacity = FMath::Max(0.0f, (Settings ? Settings->BaseCarryCapacity : 0.0f)
		+ (TalentTree ? TalentTree->GetCarryCapacityBonus() : 0.0f));
	const float NewWeight = static_cast<float>(FMath::Min(TotalWeight, static_cast<double>(MAX_flt)));
	const float LoadRatio = NewCapacity > 0.0f ? NewWeight / NewCapacity : (NewWeight > 0.0f ? MAX_flt : 0.0f);
	const float NewMultiplier = Settings ? Settings->GetLoadSpeedMultiplier(LoadRatio) : 1.0f;
	const bool bChanged = !FMath::IsNearlyEqual(CurrentWeight, NewWeight)
		|| !FMath::IsNearlyEqual(CarryCapacity, NewCapacity)
		|| !FMath::IsNearlyEqual(LoadMoveSpeedMultiplier, NewMultiplier);
	CurrentWeight = NewWeight;
	CarryCapacity = NewCapacity;
	LoadMoveSpeedMultiplier = FMath::Max(0.0f, NewMultiplier);
	if (bChanged)
	{
		OnInventoryLoadChanged.Broadcast(CurrentWeight, CarryCapacity, LoadMoveSpeedMultiplier);
		if (URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent())
		{
			ASC->Server_RefreshTotalAttributeState();
		}
		if (AActor* OwnerActor = GetOwner()) OwnerActor->ForceNetUpdate();
	}
	return true;
}

void UInventoryComponent::Server_ClearItem(const FUniqueNetIdRepl& UserId)
{
	if (HasAuthority())
	{
		ItemDatas.Clear();
		Server_RebuildInventorySize();
		Server_RebuildCarryState();
		Client_InitItems();
		ServerSaveGame(UserId);
	}
}

void UInventoryComponent::Server_GetItems(TArray<FItemData>& ServiceItems)
{
	if (HasAuthority())
	{
		ServiceItems = ItemDatas.ItemDatas;
	}
}

bool UInventoryComponent::Server_CheckSlot(const FString& ItemId, const int64 ChangeCount, int64& OutChangeCount, int32& OutSlot, const int32 Slot)
{
	OutChangeCount = 0;
	OutSlot = -1;
	if (!HasAuthority() || ItemId.IsEmpty() || ChangeCount == 0 || InventorySize <= 0
		|| Slot < INDEX_NONE || Slot >= InventorySize)
	{
		return false;
	}

	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UInventorySubsystem* InventorySubsystem = GameInstance ? GameInstance->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!InventorySubsystem)
	{
		return false;
	}
	FItemConfig ItemConfig;
	FItemTypeConfig ItemTypeConfig;
	FRareConfig RareConfig;
	if (!InventorySubsystem->GetItemConfigsByItemId(ItemId, ItemConfig, ItemTypeConfig, RareConfig))
	{
		return false;
	}
	const int32 MaxStack = ItemConfig.MaxStack;
	const auto CanApplyChange = [MaxStack, ChangeCount](const int64 CurrentCount)
	{
		if (CurrentCount < 0 || ChangeCount == MIN_int64)
		{
			return false;
		}
		if (ChangeCount > 0)
		{
			return CurrentCount <= MAX_int64 - ChangeCount
				&& (MaxStack <= 0 || CurrentCount + ChangeCount <= MaxStack);
		}
		return CurrentCount >= -ChangeCount;
	};

	if (Slot >= 0)
	{
		for (const FItemData& ItemData : ItemDatas.ItemDatas)
		{
			if (ItemData.Slot != Slot)
			{
				continue;
			}
			if (!ItemData.ItemId.Equals(ItemId, ESearchCase::CaseSensitive))
			{
				return false;
			}
			if (!CanApplyChange(ItemData.Count))
			{
				return false;
			}
			OutSlot = Slot;
			OutChangeCount = ChangeCount;
			return true;
		}
		if (ChangeCount < 0 || (MaxStack > 0 && ChangeCount > MaxStack))
		{
			return false;
		}
		OutSlot = Slot;
		OutChangeCount = ChangeCount;
		return true;
	}

	for (const FItemData& ItemData : ItemDatas.ItemDatas)
	{
		if (!ItemData.ItemId.Equals(ItemId, ESearchCase::CaseSensitive))
		{
			continue;
		}
		if (ChangeCount < 0)
		{
			if (!CanApplyChange(ItemData.Count))
			{
				continue;
			}
			OutSlot = ItemData.Slot;
			OutChangeCount = ChangeCount;
			return true;
		}
		if (CanApplyChange(ItemData.Count))
		{
			OutSlot = ItemData.Slot;
			OutChangeCount = ChangeCount;
			return true;
		}
	}

	if (ChangeCount < 0 || (MaxStack > 0 && ChangeCount > MaxStack))
	{
		return false;
	}
	TSet<int32> OccupiedSlots;
	for (const FItemData& ItemData : ItemDatas.ItemDatas)
	{
		OccupiedSlots.Add(ItemData.Slot);
	}
	for (int32 CandidateSlot = 0; CandidateSlot < InventorySize; ++CandidateSlot)
	{
		if (!OccupiedSlots.Contains(CandidateSlot))
		{
			OutSlot = CandidateSlot;
			OutChangeCount = ChangeCount;
			return true;
		}
	}
	return false;
}

bool UInventoryComponent::Server_CheckSlotForItem(const FString& ItemId, const int32 ItemValue, const int64 ChangeCount,
	int64& OutChangeCount, int32& OutSlot, const int32 Slot)
{
	FItemData Prototype;
	Prototype.ItemId = ItemId;
	Prototype.Value = ItemValue;
	return Server_CheckSlotForItem(Prototype, ChangeCount, OutChangeCount, OutSlot, Slot);
}

bool UInventoryComponent::Server_CheckSlotForItem(const FItemData& ItemData, const int64 ChangeCount,
	int64& OutChangeCount, int32& OutSlot, const int32 Slot)
{
	OutChangeCount = 0;
	OutSlot = INDEX_NONE;
	if (!HasAuthority() || ItemData.ItemId.IsEmpty() || ChangeCount <= 0)
	{
		return false;
	}
	const auto IsCompatibleSlot = [this, &ItemData](const int32 CandidateSlot)
	{
		const FItemData* Existing = ItemDatas.ItemDatas.FindByPredicate([CandidateSlot](const FItemData& Entry)
		{
			return Entry.Slot == CandidateSlot;
		});
		return !Existing || (Existing->ItemId.Equals(ItemData.ItemId, ESearchCase::CaseSensitive)
			&& Existing->Value == ItemData.Value
			&& Existing->AttributeValues.OrderIndependentCompareEqual(ItemData.AttributeValues));
	};
	if (Slot >= 0)
	{
		return IsCompatibleSlot(Slot)
			&& Server_CheckSlot(ItemData.ItemId, ChangeCount, OutChangeCount, OutSlot, Slot);
	}
	for (const FItemData& Existing : ItemDatas.ItemDatas)
	{
		if (Existing.ItemId.Equals(ItemData.ItemId, ESearchCase::CaseSensitive)
			&& Existing.Value == ItemData.Value
			&& Existing.AttributeValues.OrderIndependentCompareEqual(ItemData.AttributeValues)
			&& Server_CheckSlot(ItemData.ItemId, ChangeCount, OutChangeCount, OutSlot, Existing.Slot))
		{
			return true;
		}
	}
	TSet<int32> OccupiedSlots;
	for (const FItemData& Existing : ItemDatas.ItemDatas)
	{
		OccupiedSlots.Add(Existing.Slot);
	}
	for (int32 CandidateSlot = 0; CandidateSlot < InventorySize; ++CandidateSlot)
	{
		if (!OccupiedSlots.Contains(CandidateSlot)
			&& Server_CheckSlot(ItemData.ItemId, ChangeCount, OutChangeCount, OutSlot, CandidateSlot))
		{
			return true;
		}
	}
	return false;
}

bool UInventoryComponent::Client_CanReceiveItem(const FString& ItemId, const int32 ItemValue,
	const int64 Count, const int32 Slot) const
{
	FItemData Prototype;
	Prototype.ItemId = ItemId;
	Prototype.Value = ItemValue;
	return Client_CanReceiveItemData(Prototype, Count, Slot);
}

bool UInventoryComponent::Client_CanReceiveItemData(const FItemData& ItemData,
	const int64 Count, const int32 Slot) const
{
	if (ItemData.ItemId.IsEmpty() || Count <= 0 || Count == MIN_int64 || InventorySize <= 0
		|| Slot < INDEX_NONE || Slot >= InventorySize)
	{
		return false;
	}

	int32 MaxStack = 0;
	bool bConfigFound = false;
	if (UWorld* World = GetWorld())
	{
		if (UGameInstance* GameInstance = World->GetGameInstance())
		{
			if (UInventorySubsystem* InventorySubsystem = GameInstance->GetSubsystem<UInventorySubsystem>())
			{
				FItemConfig ItemConfig;
				FItemTypeConfig ItemTypeConfig;
				FRareConfig RareConfig;
				if (!InventorySubsystem->GetItemConfigsByItemId(
					ItemData.ItemId, ItemConfig, ItemTypeConfig, RareConfig))
				{
					return false;
				}
				MaxStack = ItemConfig.MaxStack;
				bConfigFound = true;
			}
		}
	}
	if (!bConfigFound)
	{
		return false;
	}

	const auto CanApply = [MaxStack, Count](const int64 CurrentCount)
	{
		return CurrentCount >= 0 && CurrentCount <= MAX_int64 - Count
			&& (MaxStack <= 0 || CurrentCount + Count <= MaxStack);
	};

	if (Slot >= 0)
	{
		const FItemData* Existing = ItemDatas.ItemDatas.FindByPredicate([Slot](const FItemData& Item)
		{
			return Item.Slot == Slot;
		});
		return !Existing
			? (MaxStack <= 0 || Count <= MaxStack)
			: Existing->ItemId.Equals(ItemData.ItemId, ESearchCase::CaseSensitive)
				&& Existing->Value == ItemData.Value
				&& Existing->AttributeValues.OrderIndependentCompareEqual(ItemData.AttributeValues)
				&& CanApply(Existing->Count);
	}

	for (const FItemData& Existing : ItemDatas.ItemDatas)
	{
		if (Existing.ItemId.Equals(ItemData.ItemId, ESearchCase::CaseSensitive)
			&& Existing.Value == ItemData.Value
			&& Existing.AttributeValues.OrderIndependentCompareEqual(ItemData.AttributeValues)
			&& CanApply(Existing.Count))
		{
			return true;
		}
	}

	TSet<int32> OccupiedSlots;
	for (const FItemData& Existing : ItemDatas.ItemDatas)
	{
		OccupiedSlots.Add(Existing.Slot);
	}
	return (MaxStack <= 0 || Count <= MaxStack)
		&& OccupiedSlots.Num() < InventorySize;
}

void UInventoryComponent::Server_RemoveItem(const FUniqueNetIdRepl& UserId, const int32 Slot, const FString& ItemId, const int64 Count)
{
	const FUniqueNetIdRepl AuthenticatedUserId = RobotPlayerComponentUtil::GetServerUserId(this);
	int64 ValidatedChangeCount = 0;
	int32 ValidatedSlot = INDEX_NONE;
	if (HasAuthority() && AuthenticatedUserId.IsValid() && Count > 0
		&& Server_CheckSlot(ItemId, -Count, ValidatedChangeCount, ValidatedSlot, Slot)
		&& ValidatedSlot == Slot && ValidatedChangeCount == -Count)
	{
		Server_ApplyItemChange(AuthenticatedUserId, Slot, ItemId, -Count, 0);
		const FItemData* UpdatedItem = ItemDatas.ItemDatas.FindByPredicate([Slot](const FItemData& Item)
		{
			return Item.Slot == Slot;
		});
		const int64 NewCount = UpdatedItem ? UpdatedItem->Count : 0;
		Client_OnItemInfo(Slot, ItemId, NewCount, -Count, 0);
	}
}

void UInventoryComponent::Server_AddItem(const FUniqueNetIdRepl& UserId, const int32 Slot, const FString& ItemId, const int64 Count, const int32 NewValue)
{
	const FUniqueNetIdRepl AuthenticatedUserId = RobotPlayerComponentUtil::GetServerUserId(this);
	int64 ValidatedChangeCount = 0;
	int32 ValidatedSlot = INDEX_NONE;
	if (HasAuthority() && AuthenticatedUserId.IsValid() && Count > 0
		&& Server_CheckSlot(ItemId, Count, ValidatedChangeCount, ValidatedSlot, Slot)
		&& ValidatedSlot == Slot && ValidatedChangeCount == Count)
	{
		Server_ApplyItemChange(AuthenticatedUserId, Slot, ItemId, Count, NewValue);
		const FItemData* UpdatedItem = ItemDatas.ItemDatas.FindByPredicate([Slot](const FItemData& Item)
		{
			return Item.Slot == Slot;
		});
		const int64 NewCount = UpdatedItem ? UpdatedItem->Count : 0;
		Client_OnItemInfo(Slot, ItemId, NewCount, Count, NewValue);
	}
}

int64 UInventoryComponent::Server_GetItemCount(const FString& ItemId) const
{
	int64 TotalCount = 0;
	for (const FItemData& ItemData : ItemDatas.ItemDatas)
	{
		if (!ItemData.ItemId.Equals(ItemId, ESearchCase::CaseSensitive) || ItemData.Count <= 0)
		{
			continue;
		}
		if (ItemData.Count > MAX_int64 - TotalCount)
		{
			return MAX_int64;
		}
		TotalCount += ItemData.Count;
	}
	return TotalCount;
}

bool UInventoryComponent::Server_ExchangeItems(const FUniqueNetIdRepl& UserId, const FString& CostItemId, const int64 CostCount,
	const FString& RewardItemId, const int64 RewardCount, const int32 RewardValue)
{
	if (!Server_ExchangeItemsNoSave(CostItemId, CostCount, RewardItemId, RewardCount, RewardValue))
	{
		return false;
	}
	ServerSaveGame(RobotPlayerComponentUtil::GetServerUserId(this));
	return true;
}

bool UInventoryComponent::Server_ExchangeItemsNoSave(const FString& CostItemId, const int64 CostCount,
	const FString& RewardItemId, const int64 RewardCount, const int32 RewardValue)
{
	const FUniqueNetIdRepl AuthenticatedUserId = RobotPlayerComponentUtil::GetServerUserId(this);
	if (!HasAuthority() || !AuthenticatedUserId.IsValid() || CostItemId.IsEmpty() || RewardItemId.IsEmpty()
		|| CostItemId.Equals(RewardItemId, ESearchCase::CaseSensitive) || CostCount <= 0 || RewardCount <= 0
		|| Server_GetItemCount(CostItemId) < CostCount)
	{
		return false;
	}

	const TArray<FItemData> OriginalItems = ItemDatas.ItemDatas;
	int64 RemainingCost = CostCount;
	for (int32 Index = ItemDatas.ItemDatas.Num() - 1; Index >= 0 && RemainingCost > 0; --Index)
	{
		const FItemData& ItemData = ItemDatas.ItemDatas[Index];
		if (!ItemData.ItemId.Equals(CostItemId, ESearchCase::CaseSensitive) || ItemData.Count <= 0)
		{
			continue;
		}
		const int64 RemovedCount = FMath::Min(ItemData.Count, RemainingCost);
		const int32 CostSlot = ItemData.Slot;
		ItemDatas.AddCount(CostSlot, CostItemId, -RemovedCount, ItemData.Value);
		RemainingCost -= RemovedCount;
	}

	// 前置总量校验保证这里必然清零；若数据被意外破坏则拒绝发放奖励。
	if (RemainingCost != 0)
	{
		ItemDatas.InitItems(OriginalItems);
		UE_LOG(LogTemp, Error, TEXT("商店交换物品时库存数据不一致，UserId=%s CostItem=%s"),
			*AuthenticatedUserId.ToString(), *CostItemId);
		return false;
	}

	// 先扣除费用再寻找奖励槽位；费用清空的槽位也应可用于接收商品。
	int64 RewardChangeCount = 0;
	int32 RewardSlot = INDEX_NONE;
	if (!Server_CheckSlot(RewardItemId, RewardCount, RewardChangeCount, RewardSlot)
		|| RewardChangeCount != RewardCount)
	{
		ItemDatas.InitItems(OriginalItems);
		return false;
	}

	ItemDatas.AddCount(RewardSlot, RewardItemId, RewardCount, RewardValue);
	Server_RebuildCarryState();
	Client_InitItems();
	return true;
}

bool UInventoryComponent::Server_ApplyItemChangeNoSave(const int32 Slot, const FString& ItemId, const int64 Count, const int32 NewValue)
{
	FItemData Change;
	Change.Slot = Slot;
	Change.ItemId = ItemId;
	Change.Count = Count;
	Change.Value = NewValue;
	return Server_ApplyItemChangeNoSave(Change);
}

bool UInventoryComponent::Server_ApplyItemChangeNoSave(const FItemData& Change)
{
	int64 ValidatedChangeCount = 0;
	int32 ValidatedSlot = INDEX_NONE;
	if (!HasAuthority() || !Server_CheckSlot(Change.ItemId, Change.Count, ValidatedChangeCount, ValidatedSlot, Change.Slot)
		|| ValidatedSlot != Change.Slot || ValidatedChangeCount != Change.Count)
	{
		return false;
	}
	const FItemData* Existing = ItemDatas.ItemDatas.FindByPredicate([&Change](const FItemData& Item)
	{
		return Item.Slot == Change.Slot;
	});
	if (Existing && (Change.Count > 0 || !Change.AttributeValues.IsEmpty())
		&& (Existing->Value != Change.Value
			|| !Existing->AttributeValues.OrderIndependentCompareEqual(Change.AttributeValues)))
	{
		return false;
	}
	if (!ItemDatas.AddCount(Change.Slot, Change.ItemId, Change.Count, Change.Value, Change.AttributeValues))
	{
		return false;
	}
	Server_RebuildInventorySize();
	Server_RebuildCarryState();
	Client_InitItems();
	return true;
}

bool UInventoryComponent::Server_ConsumeItemNoSave(const FString& ItemId, const int64 Count)
{
	if (!HasAuthority() || ItemId.IsEmpty() || Count <= 0)
	{
		return false;
	}
	return Server_ApplyItemTotalChangeNoSave(ItemId, -Count, 0);
}

bool UInventoryComponent::Server_ApplyItemTotalChangeNoSave(const FString& ItemId, const int64 Count,
	const int32 NewValue)
{
	if (!HasAuthority() || ItemId.IsEmpty() || Count == 0 || Count == MIN_int64)
	{
		return false;
	}
	TArray<FItemData> OriginalItems = ItemDatas.ItemDatas;
	if (Count < 0)
	{
		int64 Remaining = -Count;
		for (int32 Index = ItemDatas.ItemDatas.Num() - 1; Index >= 0 && Remaining > 0; --Index)
		{
			const FItemData Item = ItemDatas.ItemDatas[Index];
			if (!Item.ItemId.Equals(ItemId, ESearchCase::CaseSensitive) || Item.Count <= 0)
			{
				continue;
			}
			const int64 RemoveCount = FMath::Min(Remaining, Item.Count);
			if (!Server_ApplyItemChangeNoSave(Item.Slot, ItemId, -RemoveCount, NewValue))
			{
				Server_InitItem(OriginalItems);
				return false;
			}
			Remaining -= RemoveCount;
		}
		if (Remaining > 0)
		{
			Server_InitItem(OriginalItems);
			return false;
		}
		return true;
	}

	UInventorySubsystem* InventorySubsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	const int32 MaxStack = InventorySubsystem ? InventorySubsystem->GetItemMaxStack(ItemId) : 0;
	int64 Remaining = Count;
	while (Remaining > 0)
	{
		bool bApplied = false;
		for (const FItemData Item : ItemDatas.ItemDatas)
		{
			if (!Item.ItemId.Equals(ItemId, ESearchCase::CaseSensitive) || Item.Count < 0)
			{
				continue;
			}
			const int64 Capacity = MaxStack > 0 ? FMath::Max<int64>(0, static_cast<int64>(MaxStack) - Item.Count) : Remaining;
			const int64 AddCount = FMath::Min(Remaining, Capacity);
			if (AddCount > 0 && Server_ApplyItemChangeNoSave(Item.Slot, ItemId, AddCount, NewValue))
			{
				Remaining -= AddCount;
				bApplied = true;
				break;
			}
		}
		if (bApplied)
		{
			continue;
		}
		TSet<int32> OccupiedSlots;
		for (const FItemData& Item : ItemDatas.ItemDatas)
		{
			OccupiedSlots.Add(Item.Slot);
		}
		int32 EmptySlot = INDEX_NONE;
		for (int32 Slot = 0; Slot < InventorySize; ++Slot)
		{
			if (!OccupiedSlots.Contains(Slot))
			{
				EmptySlot = Slot;
				break;
			}
		}
		const int64 AddCount = MaxStack > 0 ? FMath::Min<int64>(Remaining, MaxStack) : Remaining;
		if (EmptySlot == INDEX_NONE || !Server_ApplyItemChangeNoSave(EmptySlot, ItemId, AddCount, NewValue))
		{
			Server_InitItem(OriginalItems);
			return false;
		}
		Remaining -= AddCount;
	}
	return true;
}

void UInventoryComponent::Client_OnItemInfo_Implementation(const int32 Slot, const FString& ItemId,
	const int64 NewCount, const int64 ChangeCount, const int32 NewValue)
{
	UE_LOG(LogTemp, Log, TEXT("当前道具数量ItemId: %s,Count: %lld"), *ItemId, NewCount);
	Client_SetSlotItem(Slot, ItemId, NewCount, NewValue);
	OnItemInfoChanged.Broadcast(ItemId, ChangeCount);
}

TMap<int32, UItemDefine*> UInventoryComponent::Client_GetItems()
{
	return ClientAllItemMap;
}

void UInventoryComponent::Client_SetSlotItem(const int32 Slot, const FString& ItemId, const int64 NewCount, const int32 NewValue)
{
	if (NewCount <= 0)
	{
		ClientAllItemMap.Remove(Slot);
		return;
	}
	if (auto ItemDefine = ClientAllItemMap.Find(Slot))
	{
		(*ItemDefine)->SetCount(NewCount);
		(*ItemDefine)->SetValue(NewValue);
	}
	else
	{
		UInventorySubsystem* InventorySubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
		check(InventorySubsystem);
		if (UItemDefine* Item = InventorySubsystem->CreateItem(ItemId, NewCount, NewValue, {}))
		{
			ClientAllItemMap.Add(Slot, Item);
		}
	}
}

void UInventoryComponent::Server_ApplyItemChange(const FUniqueNetIdRepl& UserId, const int32 Slot,
	const FString& ItemId, const int64 Count, const int32 NewValue)
{
	if (HasAuthority())
	{
		if (ItemDatas.AddCount(Slot, ItemId, Count, NewValue))
		{
			Server_RebuildInventorySize();
			Server_RebuildCarryState();
			ServerSaveGame(UserId);
		}
	}
}

void UInventoryComponent::Client_InitItems_Implementation()
{
	RebuildClientItemCache();
}

void UInventoryComponent::OnRep_ItemDatas()
{
	RebuildClientItemCache();
}

void UInventoryComponent::OnRep_InventorySize()
{
	OnInventorySizeChanged.Broadcast(InventorySize);
}

void UInventoryComponent::OnRep_InventoryLoad()
{
	OnInventoryLoadChanged.Broadcast(CurrentWeight, CarryCapacity, LoadMoveSpeedMultiplier);
	if (const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner()))
	{
		if (URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent())
		{
			ASC->Server_RefreshTotalAttributeState();
		}
	}
}

void UInventoryComponent::RebuildClientItemCache()
{
	ClientAllItemMap.Empty();
	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UInventorySubsystem* InventorySubsystem = GameInstance
		? GameInstance->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!InventorySubsystem)
	{
		return;
	}

	for (const auto& ItemData : ItemDatas.ItemDatas)
	{
		if (int64 Count = ItemData.Count; Count > 0)
		{
			if (UItemDefine* ItemDefine = InventorySubsystem->CreateItem(
				ItemData.ItemId, ItemData.Count, ItemData.Value, ItemData.AttributeValues))
			{
				ClientAllItemMap.Add(ItemData.Slot, ItemDefine);
			}
		}
	}
	OnItemsInit.Broadcast();
}

void UInventoryComponent::ServerSaveGame(const FUniqueNetIdRepl& UserId)
{
	if (HasAuthority())
	{
		UInventorySubsystem* InventorySubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
		check(InventorySubsystem);
		InventorySubsystem->SetItemDatas(UserId, ItemDatas.ItemDatas);
	}
}

