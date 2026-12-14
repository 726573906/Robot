// Fill out your copyright notice in the Description page of Project Settings.


#include "InventorySubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

#include "GameFramework/GameStateBase.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/SaveDataValidation.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Items/Data/ItemConfigDataAsset.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Login/ServerSubsystem.h"

namespace
{
	const FName InventorySaveParticipant(TEXT("Inventory"));
}

void UInventorySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

TArray<FItemData> UInventorySubsystem::GetItemDatas(const FUniqueNetIdRepl& UserId)
{
	if (auto SaveGame = GetSaveGame<UItemSaveGame>(UserId))
	{
		return SaveGame->GetItemDatas();
	}
	return {};
}

void UInventorySubsystem::SetItemDatas(const FUniqueNetIdRepl& UserId, const TArray<FItemData>& ItemDatas)
{
	if (auto SaveGame = GetSaveGame<UItemSaveGame>(UserId))
	{
		SaveGame->SetItemDatas(ItemDatas);
		ServerSaveGame(UserId);
	}
}

UItemDefine* UInventorySubsystem::CreateItem(const FString& ItemId, const int64 Count, const int32 Value,
	const TMap<FGameplayTag, float>& AttributeValues)
{
	if (const auto ItemDataAsset = GetItemConfigDataAsset())
	{
		FItemConfig ItemConfig;
		FItemTypeConfig ItemTypeConfig;
		FRareConfig RareConfig;
		if (!ItemDataAsset->GetItemConfigsByItemId(ItemId, ItemConfig, ItemTypeConfig, RareConfig))
		{
			return nullptr;
		}
		UItemDefine* ItemDefine = CreateItem(ItemConfig.Id);
		if (ItemDefine)
		{
			ItemDefine->Init(ItemConfig, ItemTypeConfig, RareConfig);
			ItemDefine->SetCount(Count);
			ItemDefine->SetValue(Value);
			ItemDefine->SetAttributeValues(AttributeValues);
		}
		return ItemDefine;
	}
	return nullptr;
}

UItemDefine* UInventorySubsystem::CreateItem(const FString& ItemId)
{
	if (const auto ItemDataAsset = GetItemConfigDataAsset())
	{
		const FString Type = ItemDataAsset->GetItemTypeByItemId(ItemId);
		if (const TSubclassOf<UItemDefine> ItemDefine = GetItemDefine(Type))
		{
			FStaticConstructObjectParameters Params(ItemDefine);
			Params.Outer = GetOuter();
			const auto NewItem = static_cast<UItemDefine*>(StaticConstructObject_Internal(Params));
			return NewItem;
		}
	}
	return nullptr;
}

int32 UInventorySubsystem::GetItemMaxStack(const FString& ItemId)
{
	if (const auto ItemDataAsset = GetItemConfigDataAsset())
	{
		FItemConfig ItemConfig;
		return ItemDataAsset->GetItemConfigByItemId(ItemId, ItemConfig) ? ItemConfig.MaxStack : 0;
	}
	return 0;
}

TSubclassOf<UItemDefine> UInventorySubsystem::GetItemDefine(const FString& ItemType)
{
	if (const auto ItemDataAsset = GetItemConfigDataAsset())
	{
		return ItemDataAsset->GetItemDefineByType(ItemType);
	}
	return UItemDefine::StaticClass();
}

bool UInventorySubsystem::GetItemConfigsByItemId(const FString& ItemId, FItemConfig& ItemConfig, FItemTypeConfig& ItemTypeConfig, FRareConfig& RareConfig)
{
	if (const auto ItemDataAsset = GetItemConfigDataAsset())
	{
		return ItemDataAsset->GetItemConfigsByItemId(ItemId, ItemConfig, ItemTypeConfig, RareConfig);
	}
	return false;
}

float UInventorySubsystem::GetRewardReadSecondsByItemId(const FString& ItemId)
{
	if (const UItemConfigDataAsset* ItemDataAsset = GetItemConfigDataAsset())
	{
		return ItemDataAsset->GetRewardReadSecondsByItemId(ItemId);
	}
	return 0.0f;
}

FString UInventorySubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_Item);
}

TSubclassOf<UBaseSaveGame> UInventorySubsystem::GetSaveGameClass()
{
	return UItemSaveGame::StaticClass();
}

void UInventorySubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	InitializePlayerInventory(FindPlayerState(UserId));
}

ARobotPlayerState* UInventorySubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || !GetWorld() || !GetWorld()->GetGameState())
	{
		return nullptr;
	}
	for (APlayerState* PlayerState : GetWorld()->GetGameState()->PlayerArray)
	{
		if (ARobotPlayerState* RobotPlayerState = Cast<ARobotPlayerState>(PlayerState))
		{
			if (RobotPlayerIdentity::Matches(RobotPlayerState->GetUniqueId(), UserId))
			{
				return RobotPlayerState;
			}
		}
	}
	return nullptr;
}

void UInventorySubsystem::InitializePlayerInventory(ARobotPlayerState* PlayerState)
{
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid())
	{
		return;
	}
	if (UInventoryComponent* InventoryComponent = PlayerState->GetComponentByClass<UInventoryComponent>())
	{
		InventoryComponent->Server_InitItem(GetItemDatas(PlayerState->GetUniqueId()));
	}
}

void UInventorySubsystem::BeginDeathTransfer(const FUniqueNetIdRepl& UserId, const int32 DeathDropId,
	const bool bUsesWorldSave, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || DeathDropId < 0 || SaveGame->GetPendingDeathDropId() != INDEX_NONE)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	SaveGame->SetPendingDeathDrop(DeathDropId, bUsesWorldSave);
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

void UInventorySubsystem::CommitDeathTransfer(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || SaveGame->GetPendingDeathDropId() == INDEX_NONE)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	const TArray<FItemData> OriginalItems = SaveGame->GetItemDatas();
	const int32 OriginalPendingId = SaveGame->GetPendingDeathDropId();
	const bool bOriginalUsesWorldSave = SaveGame->GetPendingDeathDropUsesWorldSave();
	SaveGame->SetItemDatas({});
	SaveGame->ClearPendingDeathDrop();
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		if (UInventoryComponent* InventoryComponent = PlayerState->GetComponentByClass<UInventoryComponent>())
		{
			InventoryComponent->Server_InitItem({});
		}
	}
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, OriginalItems, OriginalPendingId, bOriginalUsesWorldSave, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					CurrentSave->SetItemDatas(OriginalItems);
					CurrentSave->SetPendingDeathDrop(OriginalPendingId, bOriginalUsesWorldSave);
				}
				if (ARobotPlayerState* PlayerState = Subsystem->FindPlayerState(UserId))
				{
					if (UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>())
					{
						Inventory->Server_InitItem(OriginalItems);
					}
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UInventorySubsystem::RollbackDeathTransfer(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback)
{
	if (UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId))
	{
		SaveGame->ClearPendingDeathDrop();
		Server_SaveSaveGame(UserId, SaveGame, Callback);
		return;
	}
	if (Callback)
	{
		Callback(false);
	}
}

void UInventorySubsystem::RecoverDeathTransfer(const FUniqueNetIdRepl& UserId, const bool bDeathDropExists, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || SaveGame->GetPendingDeathDropId() == INDEX_NONE)
	{
		if (Callback)
		{
			Callback(SaveGame != nullptr);
		}
		return;
	}
	if (bDeathDropExists)
	{
		SaveGame->SetItemDatas({});
		if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
		{
			if (UInventoryComponent* InventoryComponent = PlayerState->GetComponentByClass<UInventoryComponent>())
			{
				InventoryComponent->Server_InitItem({});
			}
		}
	}
	SaveGame->ClearPendingDeathDrop();
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

int32 UInventorySubsystem::GetPendingDeathDropId(const FUniqueNetIdRepl& UserId)
{
	if (const UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId))
	{
		return SaveGame->GetPendingDeathDropId();
	}
	return INDEX_NONE;
}

bool UInventorySubsystem::GetPendingDeathDropUsesWorldSave(const FUniqueNetIdRepl& UserId)
{
	if (const UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId))
	{
		return SaveGame->GetPendingDeathDropUsesWorldSave();
	}
	return false;
}

void UInventorySubsystem::BeginManualReviveTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const TArray<FItemData>& OriginalItems,
	const TArray<FItemData>& UpdatedItems,
	const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	FGuid TransactionGuid;
	if (!SaveGame || !FGuid::Parse(TransactionId, TransactionGuid)
		|| !RobotSaveDataValidation::AreItemEntriesValid(OriginalItems)
		|| !RobotSaveDataValidation::AreItemEntriesValid(UpdatedItems))
	{
		if (Callback) Callback(false);
		return;
	}
	const FString ExistingTransactionId = SaveGame->GetPendingManualReviveTransactionId();
	if (!ExistingTransactionId.IsEmpty())
	{
		if (Callback) Callback(ExistingTransactionId == TransactionId);
		return;
	}
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->BeginPendingManualReviveTransaction(TransactionId, OriginalItems);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, OriginalItems, TransactionId, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId);
					CurrentSave && CurrentSave->GetPendingManualReviveTransactionId() == TransactionId)
				{
					CurrentSave->SetItemDatas(OriginalItems);
					CurrentSave->ClearPendingManualReviveTransaction();
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UInventorySubsystem::RollbackManualReviveTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const TArray<FItemData>& OriginalItems,
	const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty()
		|| SaveGame->GetPendingManualReviveTransactionId() != TransactionId
		|| !RobotSaveDataValidation::AreItemEntriesValid(OriginalItems))
	{
		if (Callback) Callback(false);
		return;
	}
	const TArray<FItemData> PaidItems = SaveGame->GetItemDatas();
	SaveGame->SetItemDatas(OriginalItems);
	SaveGame->ClearPendingManualReviveTransaction();
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, PaidItems, OriginalItems, TransactionId, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					CurrentSave->SetItemDatas(PaidItems);
					CurrentSave->BeginPendingManualReviveTransaction(TransactionId, OriginalItems);
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UInventorySubsystem::CompleteManualReviveTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty())
	{
		if (Callback) Callback(false);
		return;
	}
	if (SaveGame->GetPendingManualReviveTransactionId().IsEmpty())
	{
		if (Callback) Callback(true);
		return;
	}
	if (SaveGame->GetPendingManualReviveTransactionId() != TransactionId)
	{
		if (Callback) Callback(false);
		return;
	}
	const TArray<FItemData> OriginalItems = SaveGame->GetPendingManualReviveOriginalItems();
	SaveGame->ClearPendingManualReviveTransaction();
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, OriginalItems, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					CurrentSave->BeginPendingManualReviveTransaction(TransactionId, OriginalItems);
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UInventorySubsystem::RecoverManualReviveTransaction(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || SaveGame->GetPendingManualReviveTransactionId().IsEmpty())
	{
		if (Callback) Callback(SaveGame != nullptr);
		return;
	}
	const FString TransactionId = SaveGame->GetPendingManualReviveTransactionId();
	const TArray<FItemData> OriginalItems = SaveGame->GetPendingManualReviveOriginalItems();
	RollbackManualReviveTransaction(UserId, TransactionId, OriginalItems,
		[this, UserId, OriginalItems, Callback](const bool bRecovered)
	{
		if (bRecovered)
		{
			if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
			{
				if (UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>())
				{
					Inventory->Server_InitItem(OriginalItems);
				}
			}
		}
		if (Callback) Callback(bRecovered);
	});
}

FString UInventorySubsystem::GetPendingManualReviveTransactionId(const FUniqueNetIdRepl& UserId)
{
	if (const UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId))
	{
		return SaveGame->GetPendingManualReviveTransactionId();
	}
	return FString();
}

void UInventorySubsystem::ApplyInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const int32 TargetSlot, const FString& ItemId, const int64 ItemDelta, const int32 ItemValue,
	const FRobotWriteSaveCallback& Callback, const bool bRequireExactValue)
{
	FItemData ItemChange;
	ItemChange.Slot = TargetSlot;
	ItemChange.ItemId = ItemId;
	ItemChange.Count = ItemDelta;
	ItemChange.Value = ItemValue;
	ApplyInventoryTransaction(UserId, TransactionId, TargetSlot, ItemChange, Callback, bRequireExactValue);
}

void UInventorySubsystem::ApplyInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const int32 TargetSlot, const FItemData& ItemChange, const FRobotWriteSaveCallback& Callback,
	const bool bRequireExactState)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty() || TargetSlot < 0 || ItemChange.ItemId.IsEmpty()
		|| ItemChange.Count == 0 || ItemChange.Count == MIN_int64)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}

	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	if (!Inventory)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	TArray<FItemData> OriginalItems;
	Inventory->Server_GetItems(OriginalItems);
	const FItemData* ExistingTarget = OriginalItems.FindByPredicate([TargetSlot](const FItemData& Item)
	{
		return Item.Slot == TargetSlot;
	});
	if (bRequireExactState && ExistingTarget
		&& (!ExistingTarget->ItemId.Equals(ItemChange.ItemId, ESearchCase::CaseSensitive)
			|| ExistingTarget->Value != ItemChange.Value
			|| !ExistingTarget->AttributeValues.OrderIndependentCompareEqual(ItemChange.AttributeValues)))
	{
		// 有状态物品只能与同 ID、同 Value 的实例合并或扣除，禁止事务覆盖现有实例值。
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	FItemData AppliedChange = ItemChange;
	AppliedChange.Slot = TargetSlot;
	if (!Inventory->Server_ApplyItemChangeNoSave(AppliedChange))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}

	TArray<FItemData> UpdatedItems;
	Inventory->Server_GetItems(UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->AddAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	const TWeakObjectPtr<UInventoryComponent> WeakInventory(Inventory);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, WeakInventory, UserId, TransactionId, OriginalItems, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UInventoryComponent* CurrentInventory = WeakInventory.Get())
				{
					CurrentInventory->Server_InitItem(OriginalItems);
				}
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
					{
						CurrentSave->SetItemDatas(OriginalItems);
						CurrentSave->RemoveAppliedStorageTransfer(TransactionId);
					}
				}
			}
			if (Callback)
			{
				Callback(bSaved);
			}
		});
}

void UInventorySubsystem::RollbackInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const int32 TargetSlot, const FString& ItemId, const int64 ItemDelta, const int32 ItemValue,
	const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (!SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}
	if (ItemDelta == MIN_int64)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}

	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	TArray<FItemData> OriginalItems;
	if (Inventory)
	{
		Inventory->Server_GetItems(OriginalItems);
	}
	if (!Inventory || !Inventory->Server_ApplyItemChangeNoSave(TargetSlot, ItemId, -ItemDelta, ItemValue))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	TArray<FItemData> UpdatedItems;
	Inventory->Server_GetItems(UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->RemoveAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	const TWeakObjectPtr<UInventoryComponent> WeakInventory(Inventory);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, WeakInventory, UserId, TransactionId, OriginalItems, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UInventoryComponent* CurrentInventory = WeakInventory.Get())
				{
					CurrentInventory->Server_InitItem(OriginalItems);
				}
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
					{
						CurrentSave->SetItemDatas(OriginalItems);
						CurrentSave->AddAppliedStorageTransfer(TransactionId);
					}
				}
			}
			if (Callback)
			{
				Callback(bSaved);
			}
		});
}

void UInventorySubsystem::FinalizeInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || !SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		if (Callback)
		{
			Callback(SaveGame != nullptr);
		}
		return;
	}
	SaveGame->RemoveAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					CurrentSave->AddAppliedStorageTransfer(TransactionId);
				}
			}
		}
		if (Callback)
		{
			Callback(bSaved);
		}
	});
}

bool UInventorySubsystem::HasAppliedInventoryTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId)
{
	if (const UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId))
	{
		return SaveGame->HasAppliedStorageTransfer(TransactionId);
	}
	return false;
}

bool UInventorySubsystem::IsInventoryLoaded(const FUniqueNetIdRepl& UserId)
{
	return GetSaveGame<UItemSaveGame>(UserId) != nullptr;
}

void UInventorySubsystem::ApplyInventoryExchangeTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FString& CostItemId, const int64 CostCount,
	const FString& RewardItemId, const int64 RewardCount, const int32 RewardValue,
	const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty() || CostItemId.IsEmpty() || RewardItemId.IsEmpty()
		|| CostCount <= 0 || RewardCount <= 0)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}

	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	if (!Inventory)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	TArray<FItemData> OriginalItems;
	Inventory->Server_GetItems(OriginalItems);
	if (!Inventory->Server_ExchangeItemsNoSave(CostItemId, CostCount, RewardItemId, RewardCount, RewardValue))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}

	TArray<FItemData> UpdatedItems;
	Inventory->Server_GetItems(UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->AddAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	const TWeakObjectPtr<UInventoryComponent> WeakInventory(Inventory);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, WeakInventory, UserId, TransactionId, OriginalItems, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UInventoryComponent* CurrentInventory = WeakInventory.Get())
				{
					CurrentInventory->Server_InitItem(OriginalItems);
				}
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
					{
						CurrentSave->SetItemDatas(OriginalItems);
						CurrentSave->RemoveAppliedStorageTransfer(TransactionId);
					}
				}
			}
			if (Callback)
			{
				Callback(bSaved);
			}
		});
}

void UInventorySubsystem::ApplyInventoryBatchTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const TArray<FItemData>& Changes, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty() || Changes.IsEmpty())
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	if (!Inventory)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	TArray<FItemData> OriginalItems;
	Inventory->Server_GetItems(OriginalItems);
	for (const FItemData& Change : Changes)
	{
		if (Change.ItemId.IsEmpty() || Change.Count == 0 || Change.Count == MIN_int64
			|| !Inventory->Server_ApplyItemTotalChangeNoSave(Change.ItemId, Change.Count, Change.Value))
		{
			Inventory->Server_InitItem(OriginalItems);
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
	}
	TArray<FItemData> UpdatedItems;
	Inventory->Server_GetItems(UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->AddAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	const TWeakObjectPtr<UInventoryComponent> WeakInventory(Inventory);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, WeakInventory, UserId, TransactionId, OriginalItems, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UInventoryComponent* CurrentInventory = WeakInventory.Get())
				{
					CurrentInventory->Server_InitItem(OriginalItems);
				}
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
					{
						CurrentSave->SetItemDatas(OriginalItems);
						CurrentSave->RemoveAppliedStorageTransfer(TransactionId);
					}
				}
			}
			if (Callback)
			{
				Callback(bSaved);
			}
		});
}

void UInventorySubsystem::RollbackInventoryBatchTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const TArray<FItemData>& OriginalItems,
	const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty()
		|| !RobotSaveDataValidation::AreItemEntriesValid(OriginalItems))
	{
		if (Callback) Callback(false);
		return;
	}
	if (!SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		if (Callback) Callback(true);
		return;
	}
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	if (!Inventory)
	{
		if (Callback) Callback(false);
		return;
	}
	const TArray<FItemData> TransactionItems = SaveGame->GetItemDatas();
	Inventory->Server_InitItem(OriginalItems);
	SaveGame->SetItemDatas(OriginalItems);
	SaveGame->RemoveAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	const TWeakObjectPtr<UInventoryComponent> WeakInventory(Inventory);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, WeakInventory, UserId, TransactionId, TransactionItems, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventoryComponent* CurrentInventory = WeakInventory.Get())
			{
				CurrentInventory->Server_InitItem(TransactionItems);
			}
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					CurrentSave->SetItemDatas(TransactionItems);
					CurrentSave->AddAppliedStorageTransfer(TransactionId);
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UInventorySubsystem::PruneFinalizedTransactionReceipts(const FUniqueNetIdRepl& UserId,
	const TSet<FString>& ActiveTransactionIds, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (SaveGame->PruneFinalizedTransactions(ActiveTransactionIds) <= 0)
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

void UInventorySubsystem::ApplyStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId,
	const int32 TargetSlot, const FItemData& ItemData, const FRobotWriteSaveCallback& Callback)
{
	if (ItemData.Count <= 0)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	ApplyInventoryTransaction(UserId, TransferId, TargetSlot, ItemData, Callback, true);
}

bool UInventorySubsystem::RollbackStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId,
	const int32 TargetSlot, const FItemData& ItemData)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || !SaveGame->HasAppliedStorageTransfer(TransferId) || TargetSlot < 0
		|| ItemData.ItemId.IsEmpty() || ItemData.Count <= 0)
	{
		return false;
	}
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	FItemData RollbackChange = ItemData;
	RollbackChange.Slot = TargetSlot;
	RollbackChange.Count = -ItemData.Count;
	if (!Inventory || !Inventory->Server_ApplyItemChangeNoSave(RollbackChange))
	{
		return false;
	}
	TArray<FItemData> UpdatedItems;
	Inventory->Server_GetItems(UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->RemoveAppliedStorageTransfer(TransferId);
	return true;
}

void UInventorySubsystem::FinalizeStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId,
	const FRobotWriteSaveCallback& Callback)
{
	FinalizeInventoryTransaction(UserId, TransferId, Callback);
}

bool UInventorySubsystem::HasAppliedStorageTransfer(const FUniqueNetIdRepl& UserId, const FString& TransferId)
{
	return HasAppliedInventoryTransaction(UserId, TransferId);
}

void UInventorySubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	const auto ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(InventorySaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UInventorySubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UInventorySubsystem::OnServerQuitGame);
}

void UInventorySubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	Server_LoadSaveGame(UserId, [this, UserId](bool bWasSuccessful, UBaseSaveGame* InSaveGame)
	{
		if (bWasSuccessful && Cast<UItemSaveGame>(InSaveGame))
		{
			Init(UserId);
		}
		else
		{
			InitSaveGame(UserId);
			Init(UserId);
		}
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerLoad(UserId, InventorySaveParticipant, GetSaveGame<UItemSaveGame>(UserId) != nullptr);
		}
	});
}

void UInventorySubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	ServerSaveGame(UserId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, InventorySaveParticipant, bSucceeded);
		}
	});
}

int32 UInventorySubsystem::GetTotalValue(const FString& ItemId)
{
	int32 TotalValue = 0;
	if (const auto ItemDataAsset = GetItemConfigDataAsset())
	{
		return ItemDataAsset->GetTotalValue(ItemId);
	}
	return TotalValue;
}

CONFIG_DATA_ASSET(UInventorySubsystem, ItemConfigDataAsset, UItemConfigDataAsset::GetItemConfigDataAssetName())
