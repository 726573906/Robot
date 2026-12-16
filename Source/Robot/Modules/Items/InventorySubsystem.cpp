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
#include "Robot/Modules/Player/PlayerDataSubsystem.h"
#include "TimerManager.h"

namespace
{
	const FName InventorySaveParticipant(TEXT("Inventory"));

	// 本地定时重试间隔与次数上限；约 30 秒后按“收益未落盘”退款收敛。
	constexpr float RecoveryItemRetrySeconds = 1.0f;
	constexpr int32 MaxRecoveryItemRetryTicks = 30;

	FString MakeItemSignature(const int32 Slot, const FItemData& Item, const bool bExact)
	{
		TArray<FString> Attributes;
		for (const TPair<FGameplayTag, float>& Pair : Item.AttributeValues)
		{
			Attributes.Add(FString::Printf(TEXT("%s=%.9g"), *Pair.Key.ToString(), Pair.Value));
		}
		Attributes.Sort();
		return FString::Printf(TEXT("S:%d|I:%s|C:%lld|V:%d|E:%d|A:%s"), Slot, *Item.ItemId,
			Item.Count, Item.Value, bExact ? 1 : 0, *FString::Join(Attributes, TEXT(",")));
	}

	FString MakeBatchSignature(const TArray<FItemData>& Changes)
	{
		TArray<FString> Entries;
		Entries.Reserve(Changes.Num());
		for (const FItemData& Change : Changes)
		{
			Entries.Add(MakeItemSignature(Change.Slot, Change, false));
		}
		Entries.Sort();
		return FString::Join(Entries, TEXT(";"));
	}
}

void UInventorySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UInventorySubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RecoveryItemRetryTimer);
	}
	DeferredRecoveryItemPayers.Empty();
	DeferredRecoveryItemRetryCounts.Empty();
	Super::Deinitialize();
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

FString UInventorySubsystem::MakePendingTransactionKey(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId) const
{
	return RobotPlayerIdentity::MakeKey(UserId) + TEXT("|") + TransactionId;
}

bool UInventorySubsystem::JoinPendingTransaction(const FString& PendingKey, const FString& Signature,
	const FRobotWriteSaveCallback& Callback)
{
	const FString* ExistingSignature = PendingTransactionSignatures.Find(PendingKey);
	if (!ExistingSignature)
	{
		return false;
	}
	if (*ExistingSignature != Signature)
	{
		if (Callback) Callback(false);
		return true;
	}
	if (Callback) PendingTransactionCallbacks.FindOrAdd(PendingKey).Add(Callback);
	return true;
}

void UInventorySubsystem::BeginPendingTransaction(const FString& PendingKey, const FString& Signature,
	const FRobotWriteSaveCallback& Callback)
{
	PendingTransactionSignatures.Add(PendingKey, Signature);
	if (Callback) PendingTransactionCallbacks.FindOrAdd(PendingKey).Add(Callback);
}

void UInventorySubsystem::CompletePendingTransaction(const FString& PendingKey, const bool bSucceeded)
{
	PendingTransactionSignatures.Remove(PendingKey);
	TArray<FRobotWriteSaveCallback> Callbacks;
	if (TArray<FRobotWriteSaveCallback>* Existing = PendingTransactionCallbacks.Find(PendingKey))
	{
		Callbacks = MoveTemp(*Existing);
		PendingTransactionCallbacks.Remove(PendingKey);
	}
	for (FRobotWriteSaveCallback& Callback : Callbacks)
	{
		if (Callback) Callback(bSucceeded);
	}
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
	const int64 OriginalTransactionSequence = SaveGame->GetLastAppliedTransactionSequence();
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
		[WeakThis, UserId, OriginalItems, OriginalPendingId, bOriginalUsesWorldSave,
			OriginalTransactionSequence, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					// 期间有其他背包事务成功应用时不再写回旧快照，只恢复死亡转移标记等待恢复。
					if (CurrentSave->GetLastAppliedTransactionSequence() == OriginalTransactionSequence)
					{
						CurrentSave->SetItemDatas(OriginalItems);
						if (ARobotPlayerState* PlayerState = Subsystem->FindPlayerState(UserId))
						{
							if (UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>())
							{
								Inventory->Server_InitItem(OriginalItems);
							}
						}
					}
					else
					{
						UE_LOG(LogTemp, Error,
							TEXT("死亡转移回滚快照已过期，保留当前背包状态等待恢复。UserId=%s"),
							*UserId.ToString());
					}
					CurrentSave->SetPendingDeathDrop(OriginalPendingId, bOriginalUsesWorldSave);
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
	const int64 OriginalTransactionSequence = SaveGame->GetLastAppliedTransactionSequence();
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->BeginPendingManualReviveTransaction(TransactionId, OriginalItems);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, OriginalItems, TransactionId, OriginalTransactionSequence, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId);
					CurrentSave && CurrentSave->GetPendingManualReviveTransactionId() == TransactionId)
				{
					if (CurrentSave->GetLastAppliedTransactionSequence() == OriginalTransactionSequence)
					{
						CurrentSave->SetItemDatas(OriginalItems);
					}
					else
					{
						UE_LOG(LogTemp, Error,
							TEXT("手动复活事务回滚快照已过期，保留当前背包状态等待恢复。TransactionId=%s"),
							*TransactionId);
					}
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
	const int64 OriginalTransactionSequence = SaveGame->GetLastAppliedTransactionSequence();
	SaveGame->SetItemDatas(OriginalItems);
	SaveGame->ClearPendingManualReviveTransaction();
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, PaidItems, OriginalItems, TransactionId, OriginalTransactionSequence, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					// 仅在没有更新的成功事务时才写回退款前状态，避免覆盖其他系统已提交的修改。
					if (CurrentSave->GetLastAppliedTransactionSequence() == OriginalTransactionSequence)
					{
						CurrentSave->SetItemDatas(PaidItems);
						CurrentSave->BeginPendingManualReviveTransaction(TransactionId, OriginalItems);
					}
					else
					{
						UE_LOG(LogTemp, Error,
							TEXT("手动复活退款回滚快照已过期，保留当前背包状态等待恢复。TransactionId=%s"),
							*TransactionId);
					}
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

void UInventorySubsystem::BeginRecoveryItemTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FUniqueNetIdRepl& TargetUserId,
	const TArray<FItemData>& OriginalItems, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	FGuid ParsedTransaction;
	if (!SaveGame || !UserId.IsValid() || !TargetUserId.IsValid()
		|| !FGuid::Parse(TransactionId, ParsedTransaction)
		|| !RobotSaveDataValidation::AreItemEntriesValid(OriginalItems))
	{
		if (Callback) Callback(false);
		return;
	}
	if (const FRecoveryItemTransactionJournal* Existing =
		SaveGame->GetPendingRecoveryItemTransactions().Find(TransactionId))
	{
		if (Callback) Callback(RobotPlayerIdentity::Matches(Existing->TargetUserId, TargetUserId));
		return;
	}
	FRecoveryItemTransactionJournal Journal;
	Journal.TransactionId = TransactionId;
	Journal.TargetUserId = TargetUserId;
	Journal.OriginalItems = OriginalItems;
	SaveGame->AddPendingRecoveryItemTransaction(Journal);
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

void UInventorySubsystem::CompleteRecoveryItemTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || !SaveGame->GetPendingRecoveryItemTransactions().Contains(TransactionId))
	{
		if (Callback) Callback(SaveGame != nullptr);
		return;
	}
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, TransactionId, Callback](const bool bFinalized)
		{
			UInventorySubsystem* Subsystem = WeakThis.Get();
			UItemSaveGame* CurrentSave = Subsystem ? Subsystem->GetSaveGame<UItemSaveGame>(UserId) : nullptr;
			if (!Subsystem || !CurrentSave || !bFinalized)
			{
				if (Callback) Callback(false);
				return;
			}
			CurrentSave->RemovePendingRecoveryItemTransaction(TransactionId);
			Subsystem->Server_SaveSaveGame(UserId, CurrentSave, Callback);
		});
}

void UInventorySubsystem::RollbackRecoveryItemTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const TArray<FItemData>& OriginalItems,
	const FRobotWriteSaveCallback& Callback)
{
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	RollbackInventoryBatchTransaction(UserId, TransactionId, OriginalItems,
		[WeakThis, UserId, TransactionId, Callback](const bool bRolledBack)
		{
			UInventorySubsystem* Subsystem = WeakThis.Get();
			UItemSaveGame* CurrentSave = Subsystem ? Subsystem->GetSaveGame<UItemSaveGame>(UserId) : nullptr;
			if (!Subsystem || !CurrentSave || !bRolledBack)
			{
				if (Callback) Callback(false);
				return;
			}
			CurrentSave->RemovePendingRecoveryItemTransaction(TransactionId);
			Subsystem->Server_SaveSaveGame(UserId, CurrentSave, Callback);
		});
}

void UInventorySubsystem::RecoverRecoveryItemTransactions(const FUniqueNetIdRepl& UserId)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || !UserId.IsValid()) return;
	const TArray<FRecoveryItemTransactionJournal> Journals = [&SaveGame]()
	{
		TArray<FRecoveryItemTransactionJournal> Result;
		SaveGame->GetPendingRecoveryItemTransactions().GenerateValueArray(Result);
		return Result;
	}();
	for (const FRecoveryItemTransactionJournal& Journal : Journals)
	{
		UPlayerDataSubsystem* PlayerData = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>() : nullptr;
		if (!PlayerData || !PlayerData->IsRuntimeDataLoaded(Journal.TargetUserId))
		{
			// 主动加载离线目标的运行态回执，避免付款玩家必须等待目标再次上线。
			const FString PayerKey = RobotPlayerIdentity::MakeKey(UserId);
			DeferredRecoveryItemPayers.Add(PayerKey, UserId);
			// 启动本地定时重试，收敛不依赖无关玩家的上线事件。
			ScheduleRecoveryItemRetry();
			if (PlayerData)
			{
				const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
				PlayerData->EnsureRuntimeDataLoaded(Journal.TargetUserId,
					[WeakThis, UserId](const bool bLoaded)
					{
						UInventorySubsystem* Subsystem = WeakThis.Get();
						if (!Subsystem) return;
						const FString LoadedPayerKey = RobotPlayerIdentity::MakeKey(UserId);
						if (bLoaded)
						{
							Subsystem->DeferredRecoveryItemPayers.Remove(LoadedPayerKey);
							Subsystem->DeferredRecoveryItemRetryCounts.Remove(LoadedPayerKey);
							Subsystem->RecoverRecoveryItemTransactions(UserId);
						}
						else
						{
							// 加载失败也要靠本地定时器继续重试，不能只等回调成功。
							Subsystem->ScheduleRecoveryItemRetry();
						}
						if (Subsystem->DeferredRecoveryItemPayers.IsEmpty())
						{
							if (UWorld* World = Subsystem->GetWorld())
							{
								World->GetTimerManager().ClearTimer(Subsystem->RecoveryItemRetryTimer);
							}
						}
					});
			}
			continue;
		}
		if (PlayerData->HasAppliedRecoveryItemTransaction(Journal.TargetUserId, Journal.TransactionId))
		{
			CompleteRecoveryItemTransaction(UserId, Journal.TransactionId);
			continue;
		}
		const FString TransactionId = Journal.TransactionId;
		RollbackRecoveryItemTransaction(UserId, TransactionId, Journal.OriginalItems,
			[TransactionId](const bool bRolledBack)
			{
				if (!bRolledBack)
				{
					UE_LOG(LogTemp, Error, TEXT("恢复道具事务退款失败。TransactionId=%s"), *TransactionId);
				}
			});
	}
}

void UInventorySubsystem::RetryPendingRecoveryItemTransactions()
{
	const TMap<FString, FUniqueNetIdRepl> Payers = DeferredRecoveryItemPayers;
	DeferredRecoveryItemPayers.Reset();
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Payers)
	{
		const int32 RetryCount = DeferredRecoveryItemRetryCounts.FindRef(Pair.Key) + 1;
		if (RetryCount >= MaxRecoveryItemRetryTicks)
		{
			// 多次本地重试仍无法确认目标回执：按“收益未落盘”退款给付款方，保证事务收敛。
			DeferredRecoveryItemRetryCounts.Remove(Pair.Key);
			RefundDeferredRecoveryItems(Pair.Value);
			continue;
		}
		DeferredRecoveryItemRetryCounts.Add(Pair.Key, RetryCount);
		RecoverRecoveryItemTransactions(Pair.Value);
	}
	// 仍有未决付款方则维持本地重试；否则停止定时器并清理计数。
	if (DeferredRecoveryItemPayers.IsEmpty())
	{
		DeferredRecoveryItemRetryCounts.Empty();
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(RecoveryItemRetryTimer);
		}
	}
	else
	{
		ScheduleRecoveryItemRetry();
	}
}

void UInventorySubsystem::ScheduleRecoveryItemRetry()
{
	UWorld* World = GetWorld();
	if (!World || DeferredRecoveryItemPayers.IsEmpty()
		|| World->GetTimerManager().IsTimerActive(RecoveryItemRetryTimer))
	{
		return;
	}
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(RecoveryItemRetryTimer,
		[WeakThis]()
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->RetryPendingRecoveryItemTransactions();
			}
		}, RecoveryItemRetrySeconds, false);
}

void UInventorySubsystem::RefundDeferredRecoveryItems(const FUniqueNetIdRepl& UserId)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || !UserId.IsValid())
	{
		return;
	}
	TArray<FRecoveryItemTransactionJournal> Journals;
	SaveGame->GetPendingRecoveryItemTransactions().GenerateValueArray(Journals);
	for (const FRecoveryItemTransactionJournal& Journal : Journals)
	{
		RollbackRecoveryItemTransaction(UserId, Journal.TransactionId, Journal.OriginalItems,
			[TransactionId = Journal.TransactionId](const bool bRolledBack)
			{
				if (!bRolledBack)
				{
					UE_LOG(LogTemp, Error,
						TEXT("恢复道具事务超时退款失败，等待下次恢复。TransactionId=%s"), *TransactionId);
				}
			});
	}
}

bool UInventorySubsystem::ApplyInventorySlotDelta(const FUniqueNetIdRepl& UserId,
	const TArray<FItemData>& Delta)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	if (!SaveGame || !Inventory)
	{
		return false;
	}
	if (Delta.IsEmpty())
	{
		return true;
	}
	TArray<FItemData> BeforeDelta;
	Inventory->Server_GetItems(BeforeDelta);
	// 先执行减量腾出空间，再执行增量；任一步失败都只恢复本次操作前的当前状态。
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		for (const FItemData& Change : Delta)
		{
			const bool bRemoval = Change.Count < 0;
			if ((Pass == 0) != bRemoval)
			{
				continue;
			}
			if (!Inventory->Server_ApplyItemChangeNoSave(Change))
			{
				Inventory->Server_InitItem(BeforeDelta);
				return false;
			}
		}
	}
	TArray<FItemData> UpdatedItems;
	Inventory->Server_GetItems(UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	return true;
}

bool UInventorySubsystem::UndoInventoryTransactionDelta(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const TArray<FItemData>& AppliedDelta)
{
	UItemSaveGame* SaveGame = GetSaveGame<UItemSaveGame>(UserId);
	if (!SaveGame || !SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		return false;
	}
	TArray<FItemData> UndoDelta;
	UndoDelta.Reserve(AppliedDelta.Num());
	for (const FItemData& Change : AppliedDelta)
	{
		if (Change.Count == MIN_int64 || Change.Count == 0)
		{
			return false;
		}
		FItemData Undo = Change;
		Undo.Count = -Change.Count;
		UndoDelta.Add(Undo);
	}
	if (UndoDelta.IsEmpty())
	{
		SaveGame->RemoveAppliedStorageTransfer(TransactionId);
		return true;
	}
	if (!ApplyInventorySlotDelta(UserId, UndoDelta))
	{
		return false;
	}
	SaveGame->RemoveAppliedStorageTransfer(TransactionId);
	return true;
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
	FItemData RequestedChange = ItemChange;
	RequestedChange.Slot = TargetSlot;
	const FString Signature = MakeItemSignature(TargetSlot, RequestedChange, bRequireExactState);
	const FString PendingKey = MakePendingTransactionKey(UserId, TransactionId);
	if (JoinPendingTransaction(PendingKey, Signature, Callback))
	{
		return;
	}
	if (SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		FString ExistingSignature;
		if (SaveGame->GetAppliedTransactionSignature(TransactionId, ExistingSignature)
			&& ExistingSignature != Signature)
		{
			if (Callback) Callback(false);
			return;
		}
		if (Callback) Callback(true);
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
	const TArray<FItemData> AppliedDelta = UItemSaveGame::ComputeSlotDelta(OriginalItems, UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->AddAppliedStorageTransfer(TransactionId, AppliedDelta, Signature);
	BeginPendingTransaction(PendingKey, Signature, Callback);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, AppliedDelta, PendingKey](const bool bSaved)
		{
			if (!bSaved)
			{
				// 只撤销本事务的增量；写回事务开始时的整份快照会覆盖期间已成功的其他事务。
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					if (!Subsystem->UndoInventoryTransactionDelta(UserId, TransactionId, AppliedDelta))
					{
						UE_LOG(LogTemp, Error,
							TEXT("背包事务回滚无法安全撤销，保留回执等待恢复。TransactionId=%s"),
							*TransactionId);
					}
				}
			}
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->CompletePendingTransaction(PendingKey, bSaved);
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
	TArray<FItemData> AppliedDelta;
	FString Signature;
	SaveGame->GetAppliedTransactionSignature(TransactionId, Signature);
	if (SaveGame->GetAppliedTransactionDelta(TransactionId, AppliedDelta))
	{
		if (!UndoInventoryTransactionDelta(UserId, TransactionId, AppliedDelta))
		{
			if (Callback) Callback(false);
			return;
		}
		const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
		Server_SaveSaveGame(UserId, SaveGame,
			[WeakThis, UserId, TransactionId, AppliedDelta, Signature, Callback](const bool bSaved)
			{
				if (!bSaved)
				{
					if (UInventorySubsystem* Subsystem = WeakThis.Get())
					{
						if (Subsystem->ApplyInventorySlotDelta(UserId, AppliedDelta))
						{
							if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
							{
								CurrentSave->AddAppliedStorageTransfer(TransactionId, AppliedDelta, Signature);
							}
						}
						else
						{
							UE_LOG(LogTemp, Error,
								TEXT("背包单项回滚未落盘且补偿失败，等待恢复。TransactionId=%s"),
								*TransactionId);
						}
					}
				}
				if (Callback) Callback(bSaved);
			});
		return;
	}

	// 兼容没有精确增量的旧存档。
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
	// 回滚本身是一次逆增量；保存失败时也只把该逆增量再撤销一次，不写回滚前的整份快照。
	const TArray<FItemData> RollbackDelta = UItemSaveGame::ComputeSlotDelta(OriginalItems, UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->RemoveAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, RollbackDelta, Signature, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					TArray<FItemData> UndoDelta;
					bool bValid = true;
					for (const FItemData& Change : RollbackDelta)
					{
						if (Change.Count == MIN_int64 || Change.Count == 0)
						{
							bValid = false;
							break;
						}
						FItemData Undo = Change;
						Undo.Count = -Change.Count;
						UndoDelta.Add(Undo);
					}
					if (bValid && Subsystem->ApplyInventorySlotDelta(UserId, UndoDelta))
					{
						if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
						{
							CurrentSave->AddAppliedStorageTransfer(TransactionId, UndoDelta, Signature);
						}
					}
					else
					{
						UE_LOG(LogTemp, Error,
							TEXT("背包事务回滚补偿失败，保留当前状态等待恢复。TransactionId=%s"),
							*TransactionId);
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
	TArray<FItemData> FinalizedDelta;
	FString FinalizedSignature;
	SaveGame->GetAppliedTransactionDelta(TransactionId, FinalizedDelta);
	SaveGame->GetAppliedTransactionSignature(TransactionId, FinalizedSignature);
	SaveGame->RemoveAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, FinalizedDelta, FinalizedSignature, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
				{
					CurrentSave->AddAppliedStorageTransfer(TransactionId, FinalizedDelta, FinalizedSignature);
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
	const FString Signature = FString::Printf(TEXT("X:%s:%lld>%s:%lld:%d"), *CostItemId, CostCount,
		*RewardItemId, RewardCount, RewardValue);
	const FString PendingKey = MakePendingTransactionKey(UserId, TransactionId);
	if (JoinPendingTransaction(PendingKey, Signature, Callback))
	{
		return;
	}
	if (SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		FString ExistingSignature;
		if (SaveGame->GetAppliedTransactionSignature(TransactionId, ExistingSignature)
			&& ExistingSignature != Signature)
		{
			if (Callback) Callback(false);
			return;
		}
		if (Callback) Callback(true);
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
	const TArray<FItemData> AppliedDelta = UItemSaveGame::ComputeSlotDelta(OriginalItems, UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->AddAppliedStorageTransfer(TransactionId, AppliedDelta, Signature);
	BeginPendingTransaction(PendingKey, Signature, Callback);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, AppliedDelta, PendingKey](const bool bSaved)
		{
			if (!bSaved)
			{
				// 只撤销本事务的增量；写回事务开始时的整份快照会覆盖期间已成功的其他事务。
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					if (!Subsystem->UndoInventoryTransactionDelta(UserId, TransactionId, AppliedDelta))
					{
						UE_LOG(LogTemp, Error,
							TEXT("背包事务回滚无法安全撤销，保留回执等待恢复。TransactionId=%s"),
							*TransactionId);
					}
				}
			}
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->CompletePendingTransaction(PendingKey, bSaved);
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
	const FString Signature = TEXT("B:") + MakeBatchSignature(Changes);
	const FString PendingKey = MakePendingTransactionKey(UserId, TransactionId);
	if (JoinPendingTransaction(PendingKey, Signature, Callback))
	{
		return;
	}
	if (SaveGame->HasAppliedStorageTransfer(TransactionId))
	{
		FString ExistingSignature;
		if (SaveGame->GetAppliedTransactionSignature(TransactionId, ExistingSignature)
			&& ExistingSignature != Signature)
		{
			if (Callback) Callback(false);
			return;
		}
		if (Callback) Callback(true);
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
	const TArray<FItemData> AppliedDelta = UItemSaveGame::ComputeSlotDelta(OriginalItems, UpdatedItems);
	SaveGame->SetItemDatas(UpdatedItems);
	SaveGame->AddAppliedStorageTransfer(TransactionId, AppliedDelta, Signature);
	BeginPendingTransaction(PendingKey, Signature, Callback);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, AppliedDelta, PendingKey](const bool bSaved)
		{
			if (!bSaved)
			{
				// 只撤销本事务的增量；写回事务开始时的整份快照会覆盖期间已成功的其他事务。
				if (UInventorySubsystem* Subsystem = WeakThis.Get())
				{
					if (!Subsystem->UndoInventoryTransactionDelta(UserId, TransactionId, AppliedDelta))
					{
						UE_LOG(LogTemp, Error,
							TEXT("背包事务回滚无法安全撤销，保留回执等待恢复。TransactionId=%s"),
							*TransactionId);
					}
				}
			}
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->CompletePendingTransaction(PendingKey, bSaved);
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
	// 优先用存档中持久化的本事务增量做精确撤销：跨重启恢复与并发事务都不会被旧快照覆盖。
	TArray<FItemData> AppliedDelta;
	FString AppliedSignature;
	SaveGame->GetAppliedTransactionSignature(TransactionId, AppliedSignature);
	if (SaveGame->GetAppliedTransactionDelta(TransactionId, AppliedDelta))
	{
		if (!UndoInventoryTransactionDelta(UserId, TransactionId, AppliedDelta))
		{
			UE_LOG(LogTemp, Error,
				TEXT("背包批量事务无法安全撤销，保留回执等待恢复。TransactionId=%s"),
				*TransactionId);
			if (Callback) Callback(false);
			return;
		}
		const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
		Server_SaveSaveGame(UserId, SaveGame,
			[WeakThis, UserId, TransactionId, AppliedDelta, AppliedSignature, Callback](const bool bSaved)
			{
				if (!bSaved)
				{
					if (UInventorySubsystem* Subsystem = WeakThis.Get())
					{
						if (Subsystem->ApplyInventorySlotDelta(UserId, AppliedDelta))
						{
							if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
							{
								CurrentSave->AddAppliedStorageTransfer(TransactionId, AppliedDelta, AppliedSignature);
							}
						}
						else
						{
							UE_LOG(LogTemp, Error,
								TEXT("背包批量回滚未落盘且补偿失败，等待恢复。TransactionId=%s"),
								*TransactionId);
						}
					}
				}
				if (Callback) Callback(bSaved);
			});
		return;
	}

	// 旧存档没有增量记录，只能使用整份快照；此时必须确认没有更新的成功事务。
	if (SaveGame->HasNewerAppliedTransaction(TransactionId))
	{
		UE_LOG(LogTemp, Error,
			TEXT("拒绝用过期快照回滚背包事务，保留回执等待恢复。TransactionId=%s"), *TransactionId);
		if (Callback) Callback(false);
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
	const TArray<FItemData> RestoreDelta = UItemSaveGame::ComputeSlotDelta(OriginalItems, TransactionItems);
	Inventory->Server_InitItem(OriginalItems);
	SaveGame->SetItemDatas(OriginalItems);
	SaveGame->RemoveAppliedStorageTransfer(TransactionId);
	const TWeakObjectPtr<UInventorySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, RestoreDelta, AppliedSignature, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			// 补偿回滚只需把回滚造成的增量再逆过来，不能写回整份旧快照。
			if (UInventorySubsystem* Subsystem = WeakThis.Get())
			{
				if (Subsystem->ApplyInventorySlotDelta(UserId, RestoreDelta))
				{
					if (UItemSaveGame* CurrentSave = Subsystem->GetSaveGame<UItemSaveGame>(UserId))
					{
						CurrentSave->AddAppliedStorageTransfer(TransactionId, RestoreDelta, AppliedSignature);
					}
				}
				else
				{
					UE_LOG(LogTemp, Error,
						TEXT("背包批量回滚补偿失败，保留当前状态等待恢复。TransactionId=%s"),
						*TransactionId);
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
	Server_LoadSaveGame(UserId, [this, UserId](const bool bWasSuccessful, const bool bSaveNotFound, UBaseSaveGame* InSaveGame)
	{
		if (!bWasSuccessful)
		{
			// 区分首次运行与损坏文件：损坏文件先隔离再建空存档，避免空档覆盖原文件。
			EnsureSaveGameAfterLoad(UserId, bWasSuccessful, bSaveNotFound);
		}
		else if (!Cast<UItemSaveGame>(InSaveGame) && !GetSaveGame<UItemSaveGame>(UserId))
		{
			InitSaveGame(UserId);
		}
		if (GetSaveGame<UItemSaveGame>(UserId))
		{
			Init(UserId);
			RecoverRecoveryItemTransactions(UserId);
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
