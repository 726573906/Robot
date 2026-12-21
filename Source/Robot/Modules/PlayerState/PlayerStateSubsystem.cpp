// Fill out your copyright notice in the Description page of Project Settings.


#include "PlayerStateSubsystem.h"
#include "EngineUtils.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Data/StorageItemDatas.h"
#include "Data/StorageType.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Utility/AsyncLoad.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/Items/BaseStorageComponent.h"
#include "Robot/Modules/Items/Storage/StorageActor.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Modules/TalentTree/TalentTreeSubsystem.h"
#include "DeathActor/DeathDropActor.h"
#include "SaveGame/DeathDropSaveGame.h"

namespace
{
	const FName DeathDropSaveParticipant(TEXT("DeathDrop"));

	void SyncStorageComponents(UWorld* World, const FUniqueNetIdRepl& SaveId,
		const FStorageItemDatas& StorageData)
	{
		if (!World || StorageData.BuildingUniqueId.IsEmpty()) return;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			UBaseStorageComponent* Storage = IsValid(*It)
				? It->GetComponentByClass<UBaseStorageComponent>() : nullptr;
			if (Storage && Storage->Server_IsInitialized()
				&& RobotPlayerIdentity::Matches(Storage->Server_GetStorageSaveId(), SaveId)
				&& Storage->Server_GetBuildingUniqueId().Equals(
					StorageData.BuildingUniqueId, ESearchCase::CaseSensitive))
			{
				Storage->Server_Init(StorageData, SaveId);
			}
		}
	}
}

FString UPlayerStateSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid())
	{
		return Super::GetSaveOwnerKey(UserId);
	}
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (const UWorldContextSubsystem* SessionSubsystem = GameInstance->GetSubsystem<UWorldContextSubsystem>())
		{
			const FString WorldNamespace = SessionSubsystem->GetWorldSaveNamespace();
			return WorldNamespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *WorldNamespace);
		}
	}
	return FString();
}

ERobotSaveScope UPlayerStateSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

void UPlayerStateSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UPlayerStateSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerPlayerReady.RemoveAll(this);
	}
	RewardReadLockedStorageKeys.Empty();
	RewardReadAuthorizedStorageUsers.Empty();
	Super::Deinitialize();
}

void UPlayerStateSubsystem::Server_PlayerDeathDrop(ARobotPlayerState* PlayerState, const FTransform& DeathTransform)
{
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	TArray<FItemData> TalentDropItems;
	FString DeathTransactionId;
	if (UTalentTreeSubsystem* TalentTree = GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>())
	{
		TalentTree->GetPendingDeathDropItems(UserId, TalentDropItems, DeathTransactionId);
	}
	Server_PlayerDeathDropWithCallback(UserId, PlayerState, DeathTransform,
		TFunction<void(bool, bool)>(), TalentDropItems, DeathTransactionId);
}

void UPlayerStateSubsystem::Server_PlayerDeathDropWithCallback(const FUniqueNetIdRepl& UserId,
	ARobotPlayerState* PlayerState, const FTransform& DeathTransform,
	const TFunction<void(bool, bool)>& Callback, const TArray<FItemData>& AdditionalDropItems,
	const FString& DeathTransactionId)
{
	if (!PlayerState || !PlayerState->HasAuthority() || !UserId.IsValid()
		|| !RobotPlayerIdentity::Matches(PlayerState->GetUniqueId(), UserId)
		|| DeathTransform.ContainsNaN() || DeathTransactionId.IsEmpty())
	{
		if (Callback) Callback(false, true);
		return;
	}
	UInventoryComponent* InventoryComponent = PlayerState->GetComponentByClass<UInventoryComponent>();
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UMechanicalCoreSubsystem* MechanicalCoreSubsystem = GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
	if (InventoryComponent && InventorySubsystem && MechanicalCoreSubsystem)
	{
		const int32 PendingInventoryId = InventorySubsystem->GetPendingDeathDropId(UserId);
		const int32 PendingCoreId = MechanicalCoreSubsystem->GetPendingDeathDropId(UserId);
		if (PendingInventoryId != INDEX_NONE || PendingCoreId != INDEX_NONE)
		{
			const int32 PendingId = PendingInventoryId != INDEX_NONE ? PendingInventoryId : PendingCoreId;
			const bool bInventoryMatches = PendingInventoryId == INDEX_NONE || PendingInventoryId == PendingId;
			const bool bCoreMatches = PendingCoreId == INDEX_NONE || PendingCoreId == PendingId;
			const bool bInventoryUsesWorldSave = PendingInventoryId == INDEX_NONE
				|| InventorySubsystem->GetPendingDeathDropUsesWorldSave(UserId);
			const bool bCoreUsesWorldSave = PendingCoreId == INDEX_NONE
				|| MechanicalCoreSubsystem->GetPendingDeathDropUsesWorldSave(UserId);
			if (!bInventoryMatches || !bCoreMatches || !bInventoryUsesWorldSave || !bCoreUsesWorldSave)
			{
				UE_LOG(LogTemp, Error,
					TEXT("死亡掉落恢复事务不一致，拒绝创建新的死亡背包。UserId=%s InventoryId=%d CoreId=%d"),
					*UserId.ToString(), PendingInventoryId, PendingCoreId);
				// 尚未修改任一来源存档，保留天赋待掉落状态并允许修复事务后重试。
				if (Callback) Callback(false, true);
				return;
			}

			const FUniqueNetIdRepl WorldSaveId;
			const UDeathDropSaveGame* WorldSave = GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
			const bool bDeathDropExists = WorldSave && WorldSave->Contains(PendingId);
			const int32 RecoveryCount = (PendingInventoryId != INDEX_NONE ? 1 : 0)
				+ (PendingCoreId != INDEX_NONE ? 1 : 0);
			const TSharedRef<int32> Remaining = MakeShared<int32>(RecoveryCount);
			const TSharedRef<bool> bAllRecovered = MakeShared<bool>(true);
			const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
			const TWeakObjectPtr<ARobotPlayerState> WeakPlayerState(PlayerState);
			const auto CompleteRecovery = [WeakThis, WeakPlayerState, UserId, DeathTransform, Callback,
				AdditionalDropItems, DeathTransactionId, WorldSaveId, PendingId, bDeathDropExists,
				Remaining, bAllRecovered]()
			{
				--(*Remaining);
				if (*Remaining > 0)
				{
					return;
				}
				UPlayerStateSubsystem* Subsystem = WeakThis.Get();
				if (!Subsystem || !*bAllRecovered)
				{
					if (Callback) Callback(false, false);
					return;
				}
				if (bDeathDropExists)
				{
					Subsystem->FinishDeathDropCreation(WorldSaveId, PendingId, Callback);
					return;
				}
				if (ARobotPlayerState* CurrentPlayerState = WeakPlayerState.Get())
				{
					// 世界掉落尚未写入时，源存档已回滚，可安全重新创建完整死亡背包。
					Subsystem->Server_PlayerDeathDropWithCallback(
						UserId, CurrentPlayerState, DeathTransform, Callback, AdditionalDropItems,
						DeathTransactionId);
					return;
				}
				if (Callback) Callback(false, true);
			};
			if (PendingInventoryId != INDEX_NONE)
			{
				InventorySubsystem->RecoverDeathTransfer(UserId, bDeathDropExists,
					[CompleteRecovery, bAllRecovered](const bool bRecovered)
					{
						*bAllRecovered &= bRecovered;
						CompleteRecovery();
					});
			}
			if (PendingCoreId != INDEX_NONE)
			{
				MechanicalCoreSubsystem->RecoverDeathTransfer(UserId, bDeathDropExists,
					[CompleteRecovery, bAllRecovered](const bool bRecovered)
					{
						*bAllRecovered &= bRecovered;
						CompleteRecovery();
					});
			}
			return;
		}

		// 来源提交已经完成但最终回调/天赋确认中断时，按唯一事务 ID 接管原死亡箱，禁止再次生成。
		const FUniqueNetIdRepl ExistingWorldSaveId;
		if (const UDeathDropSaveGame* WorldSave = GetSaveGame<UDeathDropSaveGame>(ExistingWorldSaveId))
		{
			int32 ExistingStorageId = INDEX_NONE;
			WorldSave->ForEach([&ExistingStorageId, &DeathTransactionId](const int32 StorageId,
				const FStorageItemDatas& StorageData)
			{
				if (ExistingStorageId == INDEX_NONE
					&& StorageData.Type == UStorageType::GetDeathDropType()
					&& StorageData.DeathTransactionId == DeathTransactionId)
				{
					ExistingStorageId = StorageId;
				}
			});
			if (ExistingStorageId != INDEX_NONE)
			{
				FinishDeathDropCreation(ExistingWorldSaveId, ExistingStorageId, Callback);
				return;
			}
		}
		if (MechanicalCoreSubsystem->HasPendingEquipmentTransactions(UserId))
		{
			UE_LOG(LogTemp, Warning, TEXT("机械核心装备事务尚未完成，完成事务后创建死亡掉落。UserId=%s"), *UserId.ToString());
			const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
			const TWeakObjectPtr<ARobotPlayerState> WeakPlayerState(PlayerState);
			MechanicalCoreSubsystem->ResolvePendingEquipmentTransactions(UserId,
				[WeakThis, WeakPlayerState, UserId, DeathTransform, Callback, AdditionalDropItems,
					DeathTransactionId](const bool bResolved)
				{
					if (!bResolved)
					{
						UE_LOG(LogTemp, Error, TEXT("机械核心装备事务未能完成，死亡掉落保持未创建以避免复制。UserId=%s"),
							*UserId.ToString());
						if (Callback) Callback(false, true);
						return;
					}
					if (UPlayerStateSubsystem* Subsystem = WeakThis.Get())
					{
						if (ARobotPlayerState* CurrentPlayerState = WeakPlayerState.Get())
						{
							Subsystem->Server_PlayerDeathDropWithCallback(
								UserId, CurrentPlayerState, DeathTransform, Callback, AdditionalDropItems,
								DeathTransactionId);
							return;
						}
					}
					if (Callback) Callback(false, true);
				});
			return;
		}
		TArray<FItemData> ServiceItems;
		InventoryComponent->Server_GetItems(ServiceItems);
		TArray<FItemData> CoreItems;
		MechanicalCoreSubsystem->GetEquippedCoreDropItems(UserId, CoreItems);
		int32 NextDropSlot = 0;
		for (const FItemData& Item : ServiceItems)
		{
			NextDropSlot = FMath::Max(NextDropSlot, Item.Slot + 1);
		}
		for (FItemData& CoreItem : CoreItems)
		{
			CoreItem.Slot = NextDropSlot++;
		}
		ServiceItems.Append(CoreItems);
		for (FItemData AdditionalItem : AdditionalDropItems)
		{
			if (AdditionalItem.ItemId.IsEmpty() || AdditionalItem.Count <= 0)
			{
				continue;
			}
			AdditionalItem.Slot = NextDropSlot++;
			ServiceItems.Add(MoveTemp(AdditionalItem));
		}
		if (ServiceItems.IsEmpty())
		{
			// 没有物品时仍需确认天赋清空存档；失败前尚未提交任何世界掉落，费用和来源可恢复。
			if (UTalentTreeSubsystem* TalentTree = GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>())
			{
				TalentTree->FinalizeDeathReset(UserId, DeathTransactionId,
					[TalentTree = TWeakObjectPtr<UTalentTreeSubsystem>(TalentTree), UserId,
						DeathTransactionId, Callback](const bool bSaved)
					{
						if (!bSaved || !TalentTree.IsValid())
						{
							if (Callback) Callback(false, !bSaved);
							return;
						}
						TalentTree->AcknowledgeDeathReset(UserId, DeathTransactionId,
							[Callback](const bool bAcknowledged)
							{
								if (Callback) Callback(bAcknowledged, !bAcknowledged);
							});
					});
			}
			else if (Callback)
			{
				Callback(false, true);
			}
			return;
		}
		const int32 ID = GetStorageActorID();
		FStorageItemDatas ItemDatas;
		ItemDatas.ID = ID;
		ItemDatas.Type = UStorageType::GetDeathDropType();
		ItemDatas.ItemDatas = ServiceItems;
		ItemDatas.Transform = DeathTransform;
		ItemDatas.bPendingDeathInventoryCommit = true;
		ItemDatas.DeathSourceUserId = UserId;
		ItemDatas.DeathTransactionId = DeathTransactionId;
		ItemDatas.bPendingDeathTalentFinalize = true;
		// 死亡掉落属于场景世界，不属于死亡玩家。服务器重启后无需原玩家重新登录即可恢复。
		const FUniqueNetIdRepl WorldSaveId;

		InventorySubsystem->BeginDeathTransfer(UserId, ID, true,
			[this, UserId, WorldSaveId, ItemDatas, InventorySubsystem, MechanicalCoreSubsystem, Callback](const bool bJournalSaved)
		{
			if (!bJournalSaved)
			{
				if (Callback) Callback(false, true);
				return;
			}
			MechanicalCoreSubsystem->BeginDeathTransfer(UserId, ItemDatas.ID, true,
				[this, UserId, WorldSaveId, ItemDatas, InventorySubsystem, MechanicalCoreSubsystem, Callback](const bool bCoreJournalSaved)
				{
					if (!bCoreJournalSaved)
					{
						InventorySubsystem->RollbackDeathTransfer(UserId, FRobotWriteSaveCallback());
						if (Callback) Callback(false, true);
						return;
					}
					PersistStorageData(WorldSaveId, ItemDatas,
						[this, UserId, WorldSaveId, ItemDatas, InventorySubsystem, MechanicalCoreSubsystem, Callback](const bool bDropSaved)
					{
							if (!bDropSaved)
						{
								if (UDeathDropSaveGame* FailedWorldSave = GetSaveGame<UDeathDropSaveGame>(WorldSaveId))
								{
									// 写入未确认时同步回滚内存快照，避免后续普通世界保存把未提交死亡箱带入磁盘。
									FailedWorldSave->RemoveItemDatas(ItemDatas.ID);
								}
								InventorySubsystem->RollbackDeathTransfer(UserId, FRobotWriteSaveCallback());
								MechanicalCoreSubsystem->RollbackDeathTransfer(UserId, FRobotWriteSaveCallback());
							if (Callback) Callback(false, true);
							return;
						}
							InventorySubsystem->CommitDeathTransfer(UserId,
								[this, UserId, WorldSaveId, ItemDatas, MechanicalCoreSubsystem, Callback](const bool bInventoryCommitted)
								{
									if (!bInventoryCommitted)
									{
										UE_LOG(LogTemp, Error, TEXT("死亡掉落背包提交失败，保留事务等待恢复。UserId=%s"), *UserId.ToString());
										if (Callback) Callback(false, false);
										return;
									}
									MechanicalCoreSubsystem->CommitDeathTransfer(UserId,
										[this, WorldSaveId, StorageId = ItemDatas.ID, Callback](const bool bCoreCommitted)
										{
											if (bCoreCommitted)
											{
												FinishDeathDropCreation(WorldSaveId, StorageId, Callback);
											}
											else if (Callback)
											{
												Callback(false, false);
											}
										});
								});
					});
				});
		});
		return;
	}
	if (Callback) Callback(false, true);
}

void UPlayerStateSubsystem::Server_PlayerStorage(const FTransform& StorageTransform)
{
	const UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	if (!ServerSubsystem || StorageTransform.ContainsNaN())
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	FStorageItemDatas ItemDatas;
	ItemDatas.ID = GetStorageActorID();
	ItemDatas.Type = UStorageType::GetStorageType();
	ItemDatas.Transform = StorageTransform;
	PersistStorageData(WorldSaveId, ItemDatas, [this, WorldSaveId, ItemDatas](const bool bSaved)
	{
		if (bSaved)
		{
			Server_SpawnStorage(WorldSaveId, ItemDatas);
		}
	});
}

bool UPlayerStateSubsystem::Server_CommitStorageTake(UBaseStorageComponent* StorageComponent,
	ARobotPlayerState* Picker, const int32 Slot, const int64 Count)
{
	return Server_CommitStorageTakeInternal(StorageComponent, Picker, Slot, Count);
}

bool UPlayerStateSubsystem::BeginRewardReadLock(UBaseStorageComponent* StorageComponent)
{
	const FString LockKey = GetRewardReadLockKey(StorageComponent);
	const FUniqueNetIdRepl StorageSaveId = IsValid(StorageComponent)
		? StorageComponent->Server_GetStorageSaveId() : FUniqueNetIdRepl();
	const UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
	FStorageTransferJournal PendingTransfer;
	if (LockKey.IsEmpty() || RewardReadLockedStorageKeys.Contains(LockKey)
		|| CommittingStorageKeys.Contains(LockKey) || !SaveGame
		|| SaveGame->GetPendingTransfer(StorageComponent->GetID(), PendingTransfer))
	{
		return false;
	}
	FStorageItemDatas StorageData;
	if (SaveGame->GetStorageData(StorageComponent->GetID(), StorageData)
		&& !StorageData.RewardReadAuthorizedUserKey.IsEmpty())
	{
		RewardReadAuthorizedStorageUsers.Add(LockKey, StorageData.RewardReadAuthorizedUserKey);
	}
	else
	{
		RewardReadAuthorizedStorageUsers.Remove(LockKey);
	}
	RewardReadLockedStorageKeys.Add(LockKey);
	return true;
}

void UPlayerStateSubsystem::CompleteRewardRead(UBaseStorageComponent* StorageComponent,
	const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback)
{
	const FString LockKey = GetRewardReadLockKey(StorageComponent);
	if (LockKey.IsEmpty() || !UserId.IsValid() || !RewardReadLockedStorageKeys.Contains(LockKey))
	{
		if (Callback) Callback(false);
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (UserKey.IsEmpty())
	{
		if (Callback) Callback(false);
		return;
	}
	const FUniqueNetIdRepl StorageSaveId = StorageComponent->Server_GetStorageSaveId();
	UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
	FStorageItemDatas StorageData;
	if (!SaveGame || !SaveGame->GetStorageData(StorageComponent->GetID(), StorageData))
	{
		if (Callback) Callback(false);
		return;
	}
	const FString* ExistingKey = RewardReadAuthorizedStorageUsers.Find(LockKey);
	const FString StoredKey = ExistingKey && !ExistingKey->IsEmpty()
		? *ExistingKey : StorageData.RewardReadAuthorizedUserKey;
	if (!StoredKey.IsEmpty() && !RobotPlayerIdentity::MatchesStoredKey(StoredKey, UserId))
	{
		UE_LOG(LogTemp, Warning, TEXT("拒绝非首次读条玩家夺取垃圾堆领取权：Storage=%s"), *LockKey);
		if (Callback) Callback(false);
		return;
	}
	const FString PreviousRuntimeKey = RewardReadAuthorizedStorageUsers.FindRef(LockKey);
	const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	// UpdateBuildingStorageSnapshot 的所有同步失败分支已经调用传入的 Callback(false)，
	// 成功/异步保存失败也在回调中调用 Callback；此处不得再基于返回值重复回调。
	UpdateBuildingStorageSnapshot(StorageComponent,
		[UserKey](FStorageItemDatas& Data)
		{
			Data.RewardReadAuthorizedUserKey = UserKey;
			return true;
		},
		[WeakThis, LockKey, UserKey, PreviousRuntimeKey, Callback](const bool bSaved)
		{
			UPlayerStateSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				if (Callback) Callback(false);
				return;
			}
			if (bSaved)
			{
				Subsystem->RewardReadAuthorizedStorageUsers.Add(LockKey, UserKey);
			}
			else if (PreviousRuntimeKey.IsEmpty())
			{
				Subsystem->RewardReadAuthorizedStorageUsers.Remove(LockKey);
			}
			else
			{
				Subsystem->RewardReadAuthorizedStorageUsers.Add(LockKey, PreviousRuntimeKey);
			}
			if (Callback) Callback(bSaved);
		}, true);
}

void UPlayerStateSubsystem::EndRewardReadLock(UBaseStorageComponent* StorageComponent)
{
	EndRewardReadLockByKey(GetRewardReadLockKey(StorageComponent));
}

void UPlayerStateSubsystem::EndRewardReadLockByKey(const FString& LockKey)
{
	if (!LockKey.IsEmpty())
	{
		RewardReadLockedStorageKeys.Remove(LockKey);
	}
}

bool UPlayerStateSubsystem::IsRewardReadLocked(UBaseStorageComponent* StorageComponent) const
{
	const FString LockKey = GetRewardReadLockKey(StorageComponent);
	return !LockKey.IsEmpty() && RewardReadLockedStorageKeys.Contains(LockKey);
}

FString UPlayerStateSubsystem::GetRewardReadLockKey(const UBaseStorageComponent* StorageComponent) const
{
	if (!IsValid(StorageComponent) || !StorageComponent->Server_IsInitialized())
	{
		return FString();
	}
	return GetStorageRuntimeKey(StorageComponent->Server_GetStorageSaveId(), StorageComponent->GetID());
}

bool UPlayerStateSubsystem::Server_CommitStorageTakeInternal(UBaseStorageComponent* StorageComponent,
	ARobotPlayerState* Picker, const int32 Slot, const int64 Count)
{
	if (!IsValid(StorageComponent) || !IsValid(Picker) || !Picker->HasAuthority() || Slot < 0 || Count <= 0
		|| !StorageComponent->Server_IsInitialized()
		|| !StorageComponent->Server_IsWithinAccessRange(Picker->GetPawn())
		|| IsRewardReadLocked(StorageComponent))
	{
		return false;
	}

	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	const FUniqueNetIdRepl StorageSaveId = StorageComponent->Server_GetStorageSaveId();
	if (!PickerUserId.IsValid())
	{
		return false;
	}
	UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UDeathDropSaveGame* SourceSave = GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
	const FString RuntimeKey = GetStorageRuntimeKey(StorageSaveId, StorageComponent->GetID());
	if (!ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId) || !InventorySubsystem || !SourceSave)
	{
		return false;
	}
	if (CommittingStorageKeys.Contains(RuntimeKey))
	{
		return false;
	}

	FStorageTransferJournal ExistingJournal;
	if (SourceSave->GetPendingTransfer(StorageComponent->GetID(), ExistingJournal))
	{
		return false;
	}
	FStorageItemDatas SourceStorage;
	if (!SourceSave->GetStorageData(StorageComponent->GetID(), SourceStorage))
	{
		return false;
	}
	if (SourceStorage.bPendingDeathInventoryCommit || SourceStorage.bPendingDeathTalentFinalize)
	{
		return false;
	}
	if (!SourceStorage.GarbagePileId.IsEmpty())
	{
		const FString* RuntimeAuthorizedUser = RewardReadAuthorizedStorageUsers.Find(RuntimeKey);
		if (SourceStorage.RewardReadAuthorizedUserKey.IsEmpty()
			|| !RobotPlayerIdentity::MatchesStoredKey(SourceStorage.RewardReadAuthorizedUserKey, PickerUserId)
			|| (RuntimeAuthorizedUser
				&& !RobotPlayerIdentity::MatchesStoredKey(*RuntimeAuthorizedUser, PickerUserId)))
		{
			return false;
		}
	}
	const FItemData* SourceItem = SourceStorage.ItemDatas.FindByPredicate([Slot](const FItemData& Item)
	{
		return Item.Slot == Slot;
	});
	if (!SourceItem || SourceItem->Count < Count || SourceItem->ItemId.IsEmpty())
	{
		return false;
	}
	UInventoryComponent* PickerInventory = Picker->GetComponentByClass<UInventoryComponent>();
	int64 ValidatedCount = 0;
	int32 TargetSlot = INDEX_NONE;
	if (!PickerInventory || !PickerInventory->Server_CheckSlotForItem(*SourceItem,
		Count, ValidatedCount, TargetSlot)
		|| ValidatedCount != Count || TargetSlot < 0)
	{
		return false;
	}
	SourceStorage.bOpened = true;
	SourceSave->SetItemDatas(SourceStorage);
	StorageComponent->Server_Init(SourceStorage, StorageSaveId);

	FStorageTransferJournal Journal;
	Journal.TransferId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.StorageId = SourceStorage.ID;
	Journal.SourceSlot = Slot;
	Journal.TargetSlot = TargetSlot;
	Journal.ItemId = SourceItem->ItemId;
	Journal.Count = Count;
	Journal.Value = SourceItem->Value;
	Journal.AttributeValues = SourceItem->AttributeValues;
	Journal.RecipientUserId = PickerUserId;
	if (!SourceSave->BeginTransfer(Journal))
	{
		return false;
	}

	TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	TWeakObjectPtr<UBaseStorageComponent> WeakStorage(StorageComponent);
	Server_SaveSaveGame(StorageSaveId, SourceSave,
		[WeakThis, WeakStorage, StorageSaveId, Journal](const bool bJournalSaved)
		{
			UPlayerStateSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UDeathDropSaveGame* CurrentSourceSave = Subsystem->GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
			if (!bJournalSaved || !CurrentSourceSave)
			{
				if (CurrentSourceSave)
				{
					CurrentSourceSave->CancelPendingTransfer(Journal.StorageId, Journal.TransferId);
				}
				Subsystem->DiscardedStorageRuntimeKeys.Remove(
					Subsystem->GetStorageRuntimeKey(StorageSaveId, Journal.StorageId));
				return;
			}
			FStorageTransferJournal CurrentJournal;
			if (!CurrentSourceSave->GetPendingTransfer(Journal.StorageId, CurrentJournal)
				|| CurrentJournal.TransferId != Journal.TransferId)
			{
				// 箱子可能在日志保存期间被攻击摧毁；来源日志已删除时不得再把已销毁箱子的道具发给玩家。
				Subsystem->DiscardedStorageRuntimeKeys.Remove(
					Subsystem->GetStorageRuntimeKey(StorageSaveId, Journal.StorageId));
				return;
			}

			UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			if (!Inventory)
			{
				CurrentSourceSave->CancelPendingTransfer(Journal.StorageId, Journal.TransferId);
				Subsystem->Server_SaveSaveGame(StorageSaveId, CurrentSourceSave, FRobotWriteSaveCallback());
				return;
			}
			FItemData TransferItem;
			TransferItem.Slot = Journal.TargetSlot;
			TransferItem.ItemId = Journal.ItemId;
			TransferItem.Count = Journal.Count;
			TransferItem.Value = Journal.Value;
			TransferItem.AttributeValues = Journal.AttributeValues;
			Inventory->ApplyStorageTransfer(Journal.RecipientUserId, Journal.TransferId, Journal.TargetSlot, TransferItem,
				[WeakThis, WeakStorage, StorageSaveId, Journal, TransferItem](const bool bInventorySaved)
				{
					UPlayerStateSubsystem* InnerSubsystem = WeakThis.Get();
					if (!InnerSubsystem)
					{
						return;
					}
					if (bInventorySaved)
					{
						InnerSubsystem->FinishStorageTransfer(StorageSaveId, WeakStorage.Get(), Journal);
						return;
					}
					// 本地存档未确认写入时立即撤销运行时背包变更并解除来源容器锁。
					bool bRecipientRolledBack = false;
					if (UInventorySubsystem* CurrentInventory = InnerSubsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
					{
						bRecipientRolledBack = !CurrentInventory->HasAppliedStorageTransfer(
							Journal.RecipientUserId, Journal.TransferId)
							|| CurrentInventory->RollbackStorageTransfer(Journal.RecipientUserId, Journal.TransferId,
								Journal.TargetSlot, TransferItem);
					}
					if (!bRecipientRolledBack)
					{
						UE_LOG(LogTemp, Error,
							TEXT("容器转移保存失败且运行时背包无法回滚，保留来源事务锁等待恢复。TransferId=%s"),
							*Journal.TransferId);
						return;
					}
					if (UDeathDropSaveGame* CurrentSourceSave = InnerSubsystem->GetSaveGame<UDeathDropSaveGame>(StorageSaveId))
					{
						FStorageTransferJournal CurrentJournal;
						if (CurrentSourceSave->GetPendingTransfer(Journal.StorageId, CurrentJournal)
							&& CurrentJournal.TransferId == Journal.TransferId)
						{
							CurrentSourceSave->CancelPendingTransfer(Journal.StorageId, Journal.TransferId);
							InnerSubsystem->Server_SaveSaveGame(StorageSaveId, CurrentSourceSave, FRobotWriteSaveCallback());
						}
					}
					InnerSubsystem->DiscardedStorageRuntimeKeys.Remove(
						InnerSubsystem->GetStorageRuntimeKey(StorageSaveId, Journal.StorageId));
				});
		});
	return true;
}

bool UPlayerStateSubsystem::Server_CommitStorageOpen(UBaseStorageComponent* StorageComponent, ARobotPlayerState* Picker)
{
	return Server_CommitStorageOpenWithCallback(StorageComponent, Picker, FRobotWriteSaveCallback());
}

bool UPlayerStateSubsystem::Server_CommitStorageOpenWithCallback(UBaseStorageComponent* StorageComponent,
	ARobotPlayerState* Picker, const FRobotWriteSaveCallback& Callback)
{
	if (!IsValid(StorageComponent) || !IsValid(Picker) || !Picker->HasAuthority()
		|| !StorageComponent->Server_IsInitialized() || !StorageComponent->Server_IsWithinAccessRange(Picker->GetPawn())
		|| IsRewardReadLocked(StorageComponent))
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	if (!PickerUserId.IsValid())
	{
		return false;
	}
	UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FUniqueNetIdRepl StorageSaveId = StorageComponent->Server_GetStorageSaveId();
	UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
	if (!ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId) || !SaveGame)
	{
		return false;
	}
	FStorageItemDatas StorageData;
	if (!SaveGame->GetStorageData(StorageComponent->GetID(), StorageData)
		|| StorageData.bPendingDeathInventoryCommit || StorageData.bPendingDeathTalentFinalize)
	{
		return false;
	}
	if (StorageData.bOpened)
	{
		if (Callback) Callback(true);
		return true;
	}
	const FStorageItemDatas OriginalData = StorageData;
	StorageData.bOpened = true;
	SaveGame->SetItemDatas(StorageData);
	StorageComponent->Server_Init(StorageData, StorageSaveId);
	TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	TWeakObjectPtr<UBaseStorageComponent> WeakStorage(StorageComponent);
	Server_SaveSaveGame(StorageSaveId, SaveGame,
		[WeakThis, WeakStorage, StorageSaveId, OriginalData, Callback](const bool bSaved)
		{
			if (UPlayerStateSubsystem* Subsystem = WeakThis.Get())
			{
				if (!bSaved)
				{
					if (UDeathDropSaveGame* CurrentSave =
						Subsystem->GetSaveGame<UDeathDropSaveGame>(StorageSaveId))
					{
						CurrentSave->SetItemDatas(OriginalData);
					}
					if (UBaseStorageComponent* CurrentStorage = WeakStorage.Get())
					{
						CurrentStorage->Server_Init(OriginalData, StorageSaveId);
					}
				}
				if (Callback) Callback(bSaved);
			}
		});
	return true;
}

bool UPlayerStateSubsystem::Server_InitializePetStorage(UBaseStorageComponent* StorageComponent,
	ARobotPlayerState* OwnerPlayerState, const FString& PetId)
{
	const FUniqueNetIdRepl OwnerUserId = OwnerPlayerState ? OwnerPlayerState->GetUniqueId() : FUniqueNetIdRepl();
	if (!IsValid(StorageComponent) || !StorageComponent->HasAuthority() || !OwnerPlayerState
		|| !OwnerPlayerState->HasAuthority() || !OwnerUserId.IsValid()
		|| PetId.IsEmpty())
	{
		return false;
	}
	UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(OwnerUserId);
	if (!SaveGame) return false;
	FStorageItemDatas StorageData;
	if (SaveGame->GetBuildingStorageData(PetId, StorageData))
	{
		if (StorageData.Type != UStorageType::GetStorageType()) return false;
		TSet<int32> OccupiedSlots;
		for (const FItemData& Item : StorageData.ItemDatas)
		{
			if (Item.Slot < 0 || Item.Slot >= 25 || OccupiedSlots.Contains(Item.Slot)) return false;
			OccupiedSlots.Add(Item.Slot);
		}
		StorageData.bOpened = true;
		StorageComponent->Server_Init(StorageData, OwnerUserId);
		return StorageComponent->Server_IsInitialized();
	}
	StorageData.ID = GetStorageActorID();
	StorageData.Type = UStorageType::GetStorageType();
	StorageData.BuildingUniqueId = PetId;
	StorageData.bOpened = true;
	StorageData.Transform = IsValid(StorageComponent->GetOwner())
		? StorageComponent->GetOwner()->GetActorTransform() : FTransform::Identity;
	SaveGame->SetItemDatas(StorageData);
	DeathDropMap.Add(GetStorageRuntimeKey(OwnerUserId, StorageData.ID), StorageData);
	StorageComponent->Server_Init(StorageData, OwnerUserId);
	ServerSaveGame(OwnerUserId);
	return StorageComponent->Server_IsInitialized();
}

bool UPlayerStateSubsystem::Server_CommitStoragePut(UBaseStorageComponent* StorageComponent,
	ARobotPlayerState* Picker, const int32 InventorySlot, const int32 StorageSlot, const int64 Count)
{
	if (!IsValid(StorageComponent) || !IsValid(Picker) || !Picker->HasAuthority() || InventorySlot < 0
		|| StorageSlot < 0 || Count <= 0 || !StorageComponent->Server_IsInitialized()
		|| !StorageComponent->Server_IsWithinAccessRange(Picker->GetPawn())
		|| IsRewardReadLocked(StorageComponent))
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	const FUniqueNetIdRepl StorageSaveId = StorageComponent->Server_GetStorageSaveId();
	UDeathDropSaveGame* SourceSave = GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
	const FString RuntimeKey = GetStorageRuntimeKey(StorageSaveId, StorageComponent->GetID());
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId)
		|| !InventorySubsystem || !SourceSave || CommittingStorageKeys.Contains(RuntimeKey))
	{
		return false;
	}
	FStorageTransferJournal ExistingJournal;
	if (SourceSave->GetPendingTransfer(StorageComponent->GetID(), ExistingJournal))
	{
		return false;
	}
	FStorageItemDatas SourceStorage;
	if (!SourceSave->GetStorageData(StorageComponent->GetID(), SourceStorage)
		|| SourceStorage.bPendingDeathInventoryCommit || SourceStorage.bPendingDeathTalentFinalize)
	{
		return false;
	}
	UInventoryComponent* PickerInventory = Picker->GetComponentByClass<UInventoryComponent>();
	TArray<FItemData> PlayerItems;
	if (!PickerInventory)
	{
		return false;
	}
	PickerInventory->Server_GetItems(PlayerItems);
	const FItemData* SourceItem = PlayerItems.FindByPredicate([InventorySlot](const FItemData& Item)
	{
		return Item.Slot == InventorySlot;
	});
	if (!SourceItem || SourceItem->ItemId.IsEmpty() || SourceItem->Count < Count)
	{
		return false;
	}
	int64 ValidatedCount = 0;
	int32 ValidatedSlot = INDEX_NONE;
	if (!StorageComponent->Server_CheckSlotForItem(*SourceItem, Count,
		ValidatedCount, ValidatedSlot, StorageSlot)
		|| ValidatedCount != Count || ValidatedSlot != StorageSlot)
	{
		return false;
	}

	FStorageTransferJournal Journal;
	Journal.TransferId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.StorageId = SourceStorage.ID;
	Journal.SourceSlot = InventorySlot;
	Journal.TargetSlot = StorageSlot;
	Journal.ItemId = SourceItem->ItemId;
	Journal.Count = Count;
	Journal.Value = SourceItem->Value;
	Journal.AttributeValues = SourceItem->AttributeValues;
	Journal.RecipientUserId = PickerUserId;
	Journal.bDeposit = true;
	SourceStorage.bOpened = true;
	SourceSave->SetItemDatas(SourceStorage);
	StorageComponent->Server_Init(SourceStorage, StorageSaveId);
	if (!SourceSave->BeginTransfer(Journal))
	{
		return false;
	}

	TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	TWeakObjectPtr<UBaseStorageComponent> WeakStorage(StorageComponent);
	Server_SaveSaveGame(StorageSaveId, SourceSave,
		[WeakThis, WeakStorage, StorageSaveId, Journal](const bool bJournalSaved)
		{
			UPlayerStateSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UDeathDropSaveGame* CurrentSource = Subsystem->GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
			if (!bJournalSaved || !CurrentSource)
			{
				if (CurrentSource)
				{
					CurrentSource->CancelPendingTransfer(Journal.StorageId, Journal.TransferId);
				}
				Subsystem->DiscardedStorageRuntimeKeys.Remove(
					Subsystem->GetStorageRuntimeKey(StorageSaveId, Journal.StorageId));
				return;
			}
			FStorageTransferJournal CurrentJournal;
			if (!CurrentSource->GetPendingTransfer(Journal.StorageId, CurrentJournal)
				|| CurrentJournal.TransferId != Journal.TransferId)
			{
				// 箱子在来源日志落盘期间被摧毁时，终止尚未开始的存入事务。
				Subsystem->DiscardedStorageRuntimeKeys.Remove(
					Subsystem->GetStorageRuntimeKey(StorageSaveId, Journal.StorageId));
				return;
			}
			UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			if (!Inventory)
			{
				CurrentSource->CancelPendingTransfer(Journal.StorageId, Journal.TransferId);
				Subsystem->Server_SaveSaveGame(StorageSaveId, CurrentSource, FRobotWriteSaveCallback());
				return;
			}
			FItemData InventoryChange;
			InventoryChange.Slot = Journal.SourceSlot;
			InventoryChange.ItemId = Journal.ItemId;
			InventoryChange.Count = -Journal.Count;
			InventoryChange.Value = Journal.Value;
			InventoryChange.AttributeValues = Journal.AttributeValues;
			Inventory->ApplyInventoryTransaction(Journal.RecipientUserId, Journal.TransferId, Journal.SourceSlot,
				InventoryChange,
				[WeakThis, WeakStorage, StorageSaveId, Journal](const bool bInventorySaved)
				{
					UPlayerStateSubsystem* InnerSubsystem = WeakThis.Get();
					if (!InnerSubsystem)
					{
						return;
					}
					if (bInventorySaved)
					{
						InnerSubsystem->FinishStorageTransfer(StorageSaveId, WeakStorage.Get(), Journal);
						return;
					}
					if (UDeathDropSaveGame* CurrentSourceSave = InnerSubsystem->GetSaveGame<UDeathDropSaveGame>(StorageSaveId))
					{
						if (CurrentSourceSave->CancelPendingTransfer(Journal.StorageId, Journal.TransferId))
						{
							InnerSubsystem->Server_SaveSaveGame(StorageSaveId, CurrentSourceSave, FRobotWriteSaveCallback());
						}
					}
					InnerSubsystem->DiscardedStorageRuntimeKeys.Remove(
						InnerSubsystem->GetStorageRuntimeKey(StorageSaveId, Journal.StorageId));
				}, true);
		});
	return true;
}

bool UPlayerStateSubsystem::Server_UpdateBuildingStorage(UBaseStorageComponent* StorageComponent,
	TFunction<bool(FStorageItemDatas&)> Mutator, const FRobotWriteSaveCallback& Callback)

{
	return UpdateBuildingStorageSnapshot(StorageComponent, MoveTemp(Mutator), Callback, false);
}

bool UPlayerStateSubsystem::UpdateBuildingStorageSnapshot(UBaseStorageComponent* StorageComponent,
	TFunction<bool(FStorageItemDatas&)> Mutator, const FRobotWriteSaveCallback& Callback,
	const bool bAllowHeldRewardReadLock)
{
	const FUniqueNetIdRepl WorldSaveId;
	if (!IsValid(StorageComponent) || !StorageComponent->Server_IsInitialized() || !Mutator)
	{
		if (Callback) Callback(false);
		return false;
	}
	UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
	const FString RuntimeKey = GetStorageRuntimeKey(WorldSaveId, StorageComponent->GetID());
	FStorageTransferJournal Pending;
	FStorageItemDatas Original;
	if (!SaveGame || CommittingStorageKeys.Contains(RuntimeKey)
		|| (!bAllowHeldRewardReadLock && RewardReadLockedStorageKeys.Contains(RuntimeKey))
		|| SaveGame->GetPendingTransfer(StorageComponent->GetID(), Pending)
		|| !SaveGame->GetStorageData(StorageComponent->GetID(), Original)
		|| Original.BuildingUniqueId.IsEmpty()
		|| Original.BuildingUniqueId != StorageComponent->Server_GetBuildingUniqueId())
	{
		if (Callback) Callback(false);
		return false;
	}
	FStorageItemDatas Updated = Original;
	if (!Mutator(Updated) || Updated.ID != Original.ID || Updated.Type != Original.Type
		|| Updated.BuildingUniqueId != Original.BuildingUniqueId
		|| Updated.ItemDatas.ContainsByPredicate([StorageComponent](const FItemData& Item)
		{
			return Item.ItemId.IsEmpty() || Item.Count <= 0 || Item.Slot < 0
				|| Item.Slot >= StorageComponent->Server_GetInventorySize();
		}))
	{
		if (Callback) Callback(false);
		return false;
	}
	TSet<int32> UsedSlots;
	for (const FItemData& Item : Updated.ItemDatas)
	{
		if (UsedSlots.Contains(Item.Slot))
		{
			if (Callback) Callback(false);
			return false;
		}
		UsedSlots.Add(Item.Slot);
	}

	SaveGame->SetItemDatas(Updated);
	CommittingStorageKeys.Add(RuntimeKey);
	StorageComponent->Server_ApplyStorageSnapshot(Updated, WorldSaveId);
	TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	TWeakObjectPtr<UBaseStorageComponent> WeakStorage(StorageComponent);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakStorage, WorldSaveId, RuntimeKey, Original, Updated, Callback](const bool bSaved)
		{
			UPlayerStateSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem) return;
			Subsystem->CommittingStorageKeys.Remove(RuntimeKey);
			UDeathDropSaveGame* CurrentSave = Subsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
			UBaseStorageComponent* CurrentStorage = WeakStorage.Get();
			if (!bSaved)
			{
				if (CurrentSave) CurrentSave->SetItemDatas(Original);
				if (IsValid(CurrentStorage)) CurrentStorage->Server_ApplyStorageSnapshot(Original, WorldSaveId);
				if (Callback) Callback(false);
				return;
			}
			Subsystem->DeathDropMap.Add(RuntimeKey, Updated);
			SyncStorageComponents(Subsystem->GetWorld(), WorldSaveId, Updated);
			if (Callback) Callback(true);
		});
	return true;
}

void UPlayerStateSubsystem::SetItemDatas(const FUniqueNetIdRepl& UserId, FStorageItemDatas ItemDatas)
{
	if (auto SaveGame = GetSaveGame<UDeathDropSaveGame>(UserId))
	{
		SaveGame->SetItemDatas(ItemDatas);
		ServerSaveGame(UserId);
	}
}

void UPlayerStateSubsystem::RemoveItemDatas(const FUniqueNetIdRepl& UserId, const int32 StorageId)
{
	if (UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(UserId))
	{
		SaveGame->RemoveItemDatas(StorageId);
		ServerSaveGame(UserId);
	}
}

void UPlayerStateSubsystem::Server_InitializeBuildingStorage(AStorageActor* StorageActor)
{
	if (!IsValid(StorageActor) || !StorageActor->HasAuthority() || StorageActor->GetUniqueId().IsEmpty())
	{
		return;
	}
	UBaseStorageComponent* StorageComponent = StorageActor->GetComponentByClass<UBaseStorageComponent>();
	if (!StorageComponent)
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		return;
	}
	const FString BuildingUniqueId = StorageActor->GetUniqueId();
	FStorageItemDatas ExistingData;
	if (SaveGame->GetBuildingStorageData(BuildingUniqueId, ExistingData))
	{
		const FString RuntimeKey = GetStorageRuntimeKey(WorldSaveId, ExistingData.ID);
		DeathDropMap.Add(RuntimeKey, ExistingData);
		StorageComponent->Server_Init(ExistingData, WorldSaveId);
		return;
	}
	if (PendingBuildingStorageIds.Contains(BuildingUniqueId))
	{
		return;
	}

	FStorageItemDatas NewData;
	NewData.ID = GetStorageActorID();
	NewData.Type = UStorageType::GetStorageType();
	NewData.BuildingUniqueId = BuildingUniqueId;
	NewData.Transform = StorageActor->GetActorTransform();
	PendingBuildingStorageIds.Add(BuildingUniqueId);
	const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	const TWeakObjectPtr<AStorageActor> WeakStorageActor(StorageActor);
	PersistStorageData(WorldSaveId, NewData,
		[WeakThis, WeakStorageActor, WorldSaveId, NewData](const bool bSaved)
		{
			UPlayerStateSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			Subsystem->PendingBuildingStorageIds.Remove(NewData.BuildingUniqueId);
			if (!bSaved)
			{
				if (UDeathDropSaveGame* CurrentSave = Subsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId))
				{
					CurrentSave->RemoveItemDatas(NewData.ID);
				}
				Subsystem->DiscardedStorageRuntimeKeys.Remove(
					Subsystem->GetStorageRuntimeKey(WorldSaveId, NewData.ID));
				return;
			}
			FStorageItemDatas CurrentData;
			UDeathDropSaveGame* CurrentSave = Subsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
			if (!CurrentSave || !CurrentSave->GetBuildingStorageData(NewData.BuildingUniqueId, CurrentData)
				|| CurrentData.ID != NewData.ID)
			{
				Subsystem->DiscardedStorageRuntimeKeys.Remove(
					Subsystem->GetStorageRuntimeKey(WorldSaveId, NewData.ID));
				return;
			}
			const FString RuntimeKey = Subsystem->GetStorageRuntimeKey(WorldSaveId, CurrentData.ID);
			Subsystem->DeathDropMap.Add(RuntimeKey, CurrentData);
			AStorageActor* CurrentActor = WeakStorageActor.Get();
			if (IsValid(CurrentActor) && CurrentActor->GetUniqueId() == CurrentData.BuildingUniqueId)
			{
				if (UBaseStorageComponent* CurrentStorage =
					CurrentActor->GetComponentByClass<UBaseStorageComponent>())
				{
					CurrentStorage->Server_Init(CurrentData, WorldSaveId);
				}
			}
		});
}

bool UPlayerStateSubsystem::Server_CheckBuildingStorageRemoval(const FString& BuildingUniqueId,
	bool& bOutContainsItems, bool& bOutBusy) const
{
	bOutContainsItems = false;
	bOutBusy = false;
	if (BuildingUniqueId.IsEmpty())
	{
		return false;
	}
	if (PendingBuildingStorageIds.Contains(BuildingUniqueId))
	{
		bOutBusy = true;
		return false;
	}
	const FUniqueNetIdRepl WorldSaveId;
	const UDeathDropSaveGame* SaveGame = const_cast<UPlayerStateSubsystem*>(this)
		->GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		if (GetWorld())
		{
			for (TActorIterator<AStorageActor> It(GetWorld()); It; ++It)
			{
				if (IsValid(*It) && It->GetUniqueId() == BuildingUniqueId)
				{
					bOutBusy = true;
					return false;
				}
			}
		}
		return true;
	}
	FStorageItemDatas StorageData;
	if (!SaveGame->GetBuildingStorageData(BuildingUniqueId, StorageData))
	{
		return true;
	}
	FStorageTransferJournal PendingTransfer;
	const FString RuntimeKey = GetStorageRuntimeKey(WorldSaveId, StorageData.ID);
	if (SaveGame->GetPendingTransfer(StorageData.ID, PendingTransfer)
		|| CommittingStorageKeys.Contains(RuntimeKey)
		|| RewardReadLockedStorageKeys.Contains(RuntimeKey))
	{
		bOutBusy = true;
		return false;
	}
	bOutContainsItems = !StorageData.ItemDatas.IsEmpty();
	return !bOutContainsItems;
}

bool UPlayerStateSubsystem::Server_RemoveBuildingStorage(const FString& BuildingUniqueId,
	const bool bDiscardItems)
{
	bool bContainsItems = false;
	bool bBusy = false;
	if (!Server_CheckBuildingStorageRemoval(BuildingUniqueId, bContainsItems, bBusy))
	{
		if (!bDiscardItems && (bBusy || bContainsItems))
		{
			return false;
		}
	}
	const FUniqueNetIdRepl WorldSaveId;
	UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		return !bBusy;
	}
	FStorageItemDatas RemovedData;
	if (!SaveGame->RemoveBuildingStorageData(BuildingUniqueId, RemovedData))
	{
		return true;
	}
	const FString RuntimeKey = GetStorageRuntimeKey(WorldSaveId, RemovedData.ID);
	if (bBusy)
	{
		DiscardedStorageRuntimeKeys.Add(RuntimeKey);
	}
	DeathDropMap.Remove(RuntimeKey);
	StorageActors.Remove(RuntimeKey);
	RewardReadAuthorizedStorageUsers.Remove(RuntimeKey);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[BuildingUniqueId](const bool bSaved)
		{
			if (!bSaved)
			{
				UE_LOG(LogTemp, Error, TEXT("建筑箱内容删除未能立即落盘，将由后续世界保存重试。BuildingUniqueId=%s"),
					*BuildingUniqueId);
			}
		});
	return true;
}

TArray<FItemData> UPlayerStateSubsystem::GetItemDatas(const FUniqueNetIdRepl& UserId, const int32 ID)
{
	if (auto SaveGame = GetSaveGame<UDeathDropSaveGame>(UserId))
	{
		return SaveGame->GetItemDatas(ID);
	}
	return {};
}

void UPlayerStateSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	if (auto SaveGame = GetSaveGame<UDeathDropSaveGame>(UserId))
	{
		SaveGame->ForEach([this,UserId](const int32 ID, const FStorageItemDatas& ItemData)
		{
			FStorageItemDatas RestoredData = ItemData;
			RestoredData.ID = ID;
			if (!RestoredData.bPendingDeathInventoryCommit && RestoredData.BuildingUniqueId.IsEmpty())
			{
				Server_SpawnStorage(UserId, RestoredData);
			}
			else if (!RestoredData.BuildingUniqueId.IsEmpty())
			{
				DeathDropMap.Add(GetStorageRuntimeKey(UserId, RestoredData.ID), RestoredData);
			}
			StorageActorID = FMath::Max(StorageActorID, ID + 1);
		});
		if (!UserId.IsValid() && GetWorld())
		{
			for (TActorIterator<AStorageActor> It(GetWorld()); It; ++It)
			{
				if (IsValid(*It) && !It->GetUniqueId().IsEmpty())
				{
					Server_InitializeBuildingStorage(*It);
				}
			}
		}
	}
}

FString UPlayerStateSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_DeathDrop);
}

TSubclassOf<UBaseSaveGame> UPlayerStateSubsystem::GetSaveGameClass()
{
	return UDeathDropSaveGame::StaticClass();
}

void UPlayerStateSubsystem::PersistStorageData(const FUniqueNetIdRepl& UserId, const FStorageItemDatas& ItemDatas,
	const FRobotWriteSaveCallback& Callback)
{
	if (UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(UserId))
	{
		SaveGame->SetItemDatas(ItemDatas);
		Server_SaveSaveGame(UserId, SaveGame, Callback);
		return;
	}
	if (Callback)
	{
		Callback(false);
	}
}

void UPlayerStateSubsystem::Server_SpawnStorage(const FUniqueNetIdRepl& UserId, const FStorageItemDatas& ItemDatas)
{
	const FString RuntimeKey = GetStorageRuntimeKey(UserId, ItemDatas.ID);
	DeathDropMap.Add(RuntimeKey, ItemDatas);
	if (ItemDatas.bPendingDeathInventoryCommit || ItemDatas.bPendingDeathTalentFinalize
		|| ActivatingDeathDropKeys.Contains(RuntimeKey))
	{
		return;
	}
	if ((StorageActors.Contains(RuntimeKey) && StorageActors[RuntimeKey].IsValid())
		|| PendingStorageSpawns.Contains(RuntimeKey))
	{
		return;
	}
	const FSoftClassPath SoftClassPath = GetStorageDropActor(ItemDatas.Type);
	if (SoftClassPath.IsValid())
	{
		PendingStorageSpawns.Add(RuntimeKey);
		const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
		UAsyncLoad::AsyncLoadClass(SoftClassPath, [WeakThis, UserId, RuntimeKey](UClass* Class)
		{
			UPlayerStateSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			Subsystem->PendingStorageSpawns.Remove(RuntimeKey);
			const FStorageItemDatas* CurrentData = Subsystem->DeathDropMap.Find(RuntimeKey);
			if (CurrentData && Subsystem->GetWorld())
			{
				UClass* SpawnClass = Class;
				const bool bDeathDrop = CurrentData->Type == UStorageType::GetDeathDropType();
				const UClass* RequiredBaseClass = bDeathDrop
					? ADeathDropActor::StaticClass() : AStorageActor::StaticClass();
				if (!SpawnClass || !SpawnClass->IsChildOf(RequiredBaseClass))
				{
					SpawnClass = bDeathDrop
						? ADeathDropActor::StaticClass() : AStorageActor::StaticClass();
					UE_LOG(LogTemp, Warning,
						TEXT("储物物件配置类无效，使用项目原生后备类。Type=%d ConfigClass=%s"),
						CurrentData->Type, *GetNameSafe(Class));
				}
				FActorSpawnParameters SpawnParams;
				SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				AActor* Actor = Subsystem->GetWorld()->SpawnActor(SpawnClass, &CurrentData->Transform, SpawnParams);
				if (!Actor)
				{
					return;
				}
				Actor->SetActorTransform(CurrentData->Transform);
				if (!bDeathDrop)
				{
					if (AStorageActor* LegacyStorage = Cast<AStorageActor>(Actor))
					{
						FBuildingConfig LegacyConfig;
						LegacyConfig.Id = TEXT("LegacyStorage");
						LegacyStorage->SetData(LegacyConfig, FString(), FString(), EBuildingState::Complete,
							0, 0, 1.0f, 1.0f);
					}
				}
				if (UBaseStorageComponent* StorageComponent = Actor->GetComponentByClass<UBaseStorageComponent>())
				{
					StorageComponent->Server_Init(*CurrentData, UserId);
					Subsystem->StorageActors.Add(RuntimeKey, Actor);
				}
				else
				{
					Actor->Destroy();
				}
			}
		});
	}
}

void UPlayerStateSubsystem::FinishDeathDropCreation(const FUniqueNetIdRepl& WorldSaveId,
	const int32 StorageId,
	const TFunction<void(bool, bool)>& Callback)
{
	const FString RuntimeKey = GetStorageRuntimeKey(WorldSaveId, StorageId);
	if (ActivatingDeathDropKeys.Contains(RuntimeKey))
	{
		if (Callback) Callback(false, false);
		return;
	}
	UDeathDropSaveGame* SaveGame = GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
	FStorageItemDatas OriginalData;
	FStorageItemDatas ReadyData;
	if (!SaveGame || !SaveGame->GetStorageData(StorageId, OriginalData))
	{
		if (Callback) Callback(false, false);
		return;
	}
	ActivatingDeathDropKeys.Add(RuntimeKey);
	const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	if (!OriginalData.bPendingDeathInventoryCommit)
	{
		FinalizeDeathDropTalentState(WorldSaveId, OriginalData,
			[WeakThis, WorldSaveId, RuntimeKey, StorageId, Callback](const bool bSucceeded,
				const bool bCanRestoreSource)
		{
			if (UPlayerStateSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->ActivatingDeathDropKeys.Remove(RuntimeKey);
				if (bSucceeded)
				{
					FStorageItemDatas FinalData;
					if (const UDeathDropSaveGame* CurrentSave =
						Subsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
						CurrentSave && CurrentSave->GetStorageData(StorageId, FinalData))
					{
						Subsystem->Server_SpawnStorage(WorldSaveId, FinalData);
					}
				}
			}
			if (Callback) Callback(bSucceeded, bCanRestoreSource);
		});
		return;
	}
	if (!SaveGame->MarkDeathDropReady(StorageId, ReadyData))
	{
		ActivatingDeathDropKeys.Remove(RuntimeKey);
		if (Callback) Callback(false, false);
		return;
	}

	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WorldSaveId, RuntimeKey, OriginalData, ReadyData, Callback](const bool bSaved)
		{
			UPlayerStateSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				if (Callback) Callback(false, false);
				return;
			}
			if (!bSaved)
			{
				Subsystem->ActivatingDeathDropKeys.Remove(RuntimeKey);
				if (UDeathDropSaveGame* CurrentSave = Subsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId))
				{
					CurrentSave->SetItemDatas(OriginalData);
				}
				UE_LOG(LogTemp, Error, TEXT("死亡掉落激活存档失败，保持隐藏等待下次恢复。StorageId=%d"), OriginalData.ID);
				if (Callback) Callback(false, false);
				return;
			}
			Subsystem->FinalizeDeathDropTalentState(WorldSaveId, ReadyData,
				[WeakThis, WorldSaveId, RuntimeKey, StorageId = OriginalData.ID, Callback]
				(const bool bSucceeded, const bool bCanRestoreSource)
			{
				if (UPlayerStateSubsystem* CurrentSubsystem = WeakThis.Get())
				{
					CurrentSubsystem->ActivatingDeathDropKeys.Remove(RuntimeKey);
					if (bSucceeded)
					{
						FStorageItemDatas FinalData;
						if (const UDeathDropSaveGame* CurrentSave =
							CurrentSubsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
							CurrentSave && CurrentSave->GetStorageData(StorageId, FinalData))
						{
							CurrentSubsystem->Server_SpawnStorage(WorldSaveId, FinalData);
						}
					}
				}
				if (Callback) Callback(bSucceeded, bCanRestoreSource);
			});
		});
}

void UPlayerStateSubsystem::FinalizeDeathDropTalentState(const FUniqueNetIdRepl& WorldSaveId,
	const FStorageItemDatas& DeathDropData, const TFunction<void(bool, bool)>& Callback)
{
	if (!DeathDropData.DeathSourceUserId.IsValid())
	{
		if (Callback) Callback(true, false);
		return;
	}
	UTalentTreeSubsystem* TalentTree = GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>();
	if (!TalentTree)
	{
		if (Callback) Callback(false, false);
		return;
	}
	if (!DeathDropData.bPendingDeathTalentFinalize)
	{
		TalentTree->AcknowledgeDeathReset(DeathDropData.DeathSourceUserId,
			DeathDropData.DeathTransactionId,
			[Callback](const bool bAcknowledged)
			{
				if (Callback) Callback(bAcknowledged, false);
			});
		return;
	}
	const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	TalentTree->FinalizeDeathReset(DeathDropData.DeathSourceUserId, DeathDropData.DeathTransactionId,
		[WeakThis, WorldSaveId, DeathDropData, Callback](const bool bTalentSaved)
	{
		UPlayerStateSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem || !bTalentSaved)
		{
			if (Callback) Callback(false, false);
			return;
		}
		UDeathDropSaveGame* WorldSave = Subsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
		FStorageItemDatas CurrentData;
		if (!WorldSave || !WorldSave->GetStorageData(DeathDropData.ID, CurrentData)
			|| CurrentData.DeathTransactionId != DeathDropData.DeathTransactionId)
		{
			if (Callback) Callback(false, false);
			return;
		}
		const FStorageItemDatas OriginalData = CurrentData;
		CurrentData.bPendingDeathTalentFinalize = false;
		WorldSave->SetItemDatas(CurrentData);
		Subsystem->Server_SaveSaveGame(WorldSaveId, WorldSave,
			[WeakThis, WorldSaveId, OriginalData, Callback](const bool bWorldSaved)
		{
			if (!bWorldSaved)
			{
				if (UPlayerStateSubsystem* CurrentSubsystem = WeakThis.Get())
				{
					if (UDeathDropSaveGame* CurrentSave =
						CurrentSubsystem->GetSaveGame<UDeathDropSaveGame>(WorldSaveId))
					{
						CurrentSave->SetItemDatas(OriginalData);
					}
				}
				if (Callback) Callback(false, false);
				return;
			}
			UPlayerStateSubsystem* CurrentSubsystem = WeakThis.Get();
			UTalentTreeSubsystem* CurrentTalentTree = CurrentSubsystem && CurrentSubsystem->GetGameInstance()
				? CurrentSubsystem->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr;
			if (!CurrentTalentTree)
			{
				if (Callback) Callback(false, false);
				return;
			}
			CurrentTalentTree->AcknowledgeDeathReset(OriginalData.DeathSourceUserId,
				OriginalData.DeathTransactionId,
				[Callback](const bool bAcknowledged)
				{
					if (Callback) Callback(bAcknowledged, false);
				});
		});
	});
}

void UPlayerStateSubsystem::RecoverPendingDeathDropCreations(const FUniqueNetIdRepl& WorldSaveId)
{
	UDeathDropSaveGame* WorldSave = GetSaveGame<UDeathDropSaveGame>(WorldSaveId);
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UMechanicalCoreSubsystem* MechanicalCore = GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
	UTalentTreeSubsystem* TalentTree = GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>();
	if (!WorldSave || !Inventory || !MechanicalCore || !TalentTree)
	{
		return;
	}

	for (const FStorageItemDatas& PendingData : WorldSave->GetPendingDeathDropCreations())
	{
		const FString RuntimeKey = GetStorageRuntimeKey(WorldSaveId, PendingData.ID);
		if (!PendingData.DeathSourceUserId.IsValid() || RecoveringDeathDropKeys.Contains(RuntimeKey))
		{
			continue;
		}
		RecoveringDeathDropKeys.Add(RuntimeKey);
		const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
		Inventory->Server_LoadSaveGame(PendingData.DeathSourceUserId,
			[WeakThis, WorldSaveId, RuntimeKey, PendingData](const bool bInventoryLoaded, UBaseSaveGame*)
			{
				UPlayerStateSubsystem* Subsystem = WeakThis.Get();
				if (!Subsystem)
				{
					return;
				}
				UMechanicalCoreSubsystem* CurrentMechanicalCore = Subsystem->GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
				if (!CurrentMechanicalCore)
				{
					Subsystem->RecoveringDeathDropKeys.Remove(RuntimeKey);
					return;
				}
				CurrentMechanicalCore->Server_LoadSaveGame(PendingData.DeathSourceUserId,
					[WeakThis, WorldSaveId, RuntimeKey, PendingData, bInventoryLoaded]
					(const bool bMechanicalCoreLoaded, UBaseSaveGame*)
					{
						if (UPlayerStateSubsystem* InnerSubsystem = WeakThis.Get())
						{
							InnerSubsystem->RecoverPendingDeathDropCreationSources(WorldSaveId, RuntimeKey,
								PendingData, bInventoryLoaded, bMechanicalCoreLoaded);
						}
					});
			});
	}

	for (const FStorageItemDatas& PendingData : WorldSave->GetPendingDeathTalentFinalizations())
	{
		const FString RuntimeKey = GetStorageRuntimeKey(WorldSaveId, PendingData.ID);
		if (!PendingData.DeathSourceUserId.IsValid() || PendingData.DeathTransactionId.IsEmpty()
			|| RecoveringDeathDropKeys.Contains(RuntimeKey)
			|| ActivatingDeathDropKeys.Contains(RuntimeKey))
		{
			continue;
		}
		RecoveringDeathDropKeys.Add(RuntimeKey);
		const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
		TalentTree->Server_LoadSaveGame(PendingData.DeathSourceUserId,
			[WeakThis, WorldSaveId, RuntimeKey, StorageId = PendingData.ID]
			(const bool bTalentLoaded, UBaseSaveGame*)
		{
			if (UPlayerStateSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->RecoveringDeathDropKeys.Remove(RuntimeKey);
				if (bTalentLoaded)
				{
					Subsystem->FinishDeathDropCreation(WorldSaveId, StorageId);
				}
			}
		});
	}
}

void UPlayerStateSubsystem::RecoverPendingDeathDropCreationSources(const FUniqueNetIdRepl& WorldSaveId,
	const FString& RuntimeKey, const FStorageItemDatas& PendingData,
	const bool bInventoryLoaded, const bool bMechanicalCoreLoaded)
{
	UInventorySubsystem* CurrentInventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UMechanicalCoreSubsystem* CurrentMechanicalCore = GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
	if (!bInventoryLoaded || !bMechanicalCoreLoaded || !CurrentInventory || !CurrentMechanicalCore)
	{
		RecoveringDeathDropKeys.Remove(RuntimeKey);
		return;
	}
	const int32 PendingInventoryId = CurrentInventory->GetPendingDeathDropId(PendingData.DeathSourceUserId);
	const bool bInventoryUsesWorldSave = CurrentInventory->GetPendingDeathDropUsesWorldSave(PendingData.DeathSourceUserId);
	const int32 PendingCoreId = CurrentMechanicalCore->GetPendingDeathDropId(PendingData.DeathSourceUserId);
	const bool bCoreUsesWorldSave = CurrentMechanicalCore->GetPendingDeathDropUsesWorldSave(PendingData.DeathSourceUserId);
	if ((PendingInventoryId != INDEX_NONE && (PendingInventoryId != PendingData.ID || !bInventoryUsesWorldSave))
		|| (PendingCoreId != INDEX_NONE && (PendingCoreId != PendingData.ID || !bCoreUsesWorldSave)))
	{
		RecoveringDeathDropKeys.Remove(RuntimeKey);
		UE_LOG(LogTemp, Error,
			TEXT("死亡掉落恢复事务不匹配，保持隐藏。UserId=%s StorageId=%d InventoryId=%d CoreId=%d"),
			*PendingData.DeathSourceUserId.ToString(), PendingData.ID, PendingInventoryId, PendingCoreId);
		return;
	}

	const int32 RecoveryCount = (PendingInventoryId != INDEX_NONE ? 1 : 0)
		+ (PendingCoreId != INDEX_NONE ? 1 : 0);
	const TSharedRef<int32> Remaining = MakeShared<int32>(RecoveryCount);
	const TSharedRef<bool> bAllRecovered = MakeShared<bool>(true);
	const TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	const auto CompleteRecovery = [WeakThis, WorldSaveId, RuntimeKey, StorageId = PendingData.ID,
		Remaining, bAllRecovered]()
	{
		--(*Remaining);
		if (*Remaining <= 0)
		{
			if (UPlayerStateSubsystem* InnerSubsystem = WeakThis.Get())
			{
				InnerSubsystem->RecoveringDeathDropKeys.Remove(RuntimeKey);
				if (*bAllRecovered)
				{
					InnerSubsystem->FinishDeathDropCreation(WorldSaveId, StorageId);
				}
			}
		}
	};
	if (PendingInventoryId != INDEX_NONE)
	{
		CurrentInventory->RecoverDeathTransfer(PendingData.DeathSourceUserId, true,
			[CompleteRecovery, bAllRecovered](const bool bRecovered)
			{
				*bAllRecovered &= bRecovered;
				CompleteRecovery();
			});
	}
	if (PendingCoreId != INDEX_NONE)
	{
		CurrentMechanicalCore->RecoverDeathTransfer(PendingData.DeathSourceUserId, true,
			[CompleteRecovery, bAllRecovered](const bool bRecovered)
			{
				*bAllRecovered &= bRecovered;
				CompleteRecovery();
			});
	}
	if (RecoveryCount == 0)
	{
		RecoveringDeathDropKeys.Remove(RuntimeKey);
		FinishDeathDropCreation(WorldSaveId, PendingData.ID);
	}
}

void UPlayerStateSubsystem::FinishStorageTransfer(const FUniqueNetIdRepl& StorageSaveId,
	UBaseStorageComponent* StorageComponent, const FStorageTransferJournal& Journal)
{
	const FString RuntimeKey = GetStorageRuntimeKey(StorageSaveId, Journal.StorageId);
	if (CommittingStorageKeys.Contains(RuntimeKey))
	{
		return;
	}
	UDeathDropSaveGame* SourceSave = GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
	FStorageItemDatas OriginalStorage;
	if (!SourceSave || !SourceSave->GetStorageData(Journal.StorageId, OriginalStorage))
	{
		if (DiscardedStorageRuntimeKeys.Contains(RuntimeKey))
		{
			if (UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>())
			{
				Inventory->FinalizeStorageTransfer(Journal.RecipientUserId, Journal.TransferId);
			}
			DiscardedStorageRuntimeKeys.Remove(RuntimeKey);
		}
		return;
	}
	FStorageItemDatas UpdatedStorage;
	bool bStorageRemoved = false;
	if (!SourceSave->CommitPendingTransfer(Journal.StorageId, Journal.TransferId, UpdatedStorage, bStorageRemoved))
	{
		return;
	}
	const bool bClearRewardAuthorization = bStorageRemoved || UpdatedStorage.ItemDatas.IsEmpty() || Journal.bDeposit;
	if (bClearRewardAuthorization)
	{
		UpdatedStorage.RewardReadAuthorizedUserKey.Empty();
	}
	if (!bStorageRemoved)
	{
		if (IsValid(StorageComponent))
		{
			StorageComponent->Server_PrepareStorageDataAfterTransfer(UpdatedStorage, Journal);
		}
		SourceSave->SetItemDatas(UpdatedStorage);
	}
	CommittingStorageKeys.Add(RuntimeKey);
	TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
	TWeakObjectPtr<UBaseStorageComponent> WeakStorage(StorageComponent);
	Server_SaveSaveGame(StorageSaveId, SourceSave,
		[WeakThis, WeakStorage, StorageSaveId, RuntimeKey, OriginalStorage, UpdatedStorage, bStorageRemoved, Journal]
		(const bool bSourceSaved)
	{
		UPlayerStateSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem)
		{
			return;
		}
		Subsystem->CommittingStorageKeys.Remove(RuntimeKey);
		if (!bSourceSaved)
		{
			if (Subsystem->DiscardedStorageRuntimeKeys.Contains(RuntimeKey))
			{
				if (UInventorySubsystem* Inventory =
					Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
				{
					Inventory->FinalizeStorageTransfer(Journal.RecipientUserId, Journal.TransferId);
				}
				Subsystem->DiscardedStorageRuntimeKeys.Remove(RuntimeKey);
				return;
			}
			if (UDeathDropSaveGame* CurrentSource = Subsystem->GetSaveGame<UDeathDropSaveGame>(StorageSaveId))
			{
				CurrentSource->RestoreFailedCommit(OriginalStorage, Journal);
			}
			return;
		}

		UBaseStorageComponent* CurrentStorage = WeakStorage.Get();
		if (!CurrentStorage)
		{
			if (AActor* Actor = Subsystem->StorageActors.FindRef(RuntimeKey).Get())
			{
				CurrentStorage = Actor->GetComponentByClass<UBaseStorageComponent>();
			}
		}
		if (bStorageRemoved)
		{
			Subsystem->DeathDropMap.Remove(RuntimeKey);
			Subsystem->PendingStorageSpawns.Remove(RuntimeKey);
			AActor* StorageActor = IsValid(CurrentStorage) ? CurrentStorage->GetOwner() : nullptr;
			if (!StorageActor)
			{
				StorageActor = Subsystem->StorageActors.FindRef(RuntimeKey).Get();
			}
			Subsystem->StorageActors.Remove(RuntimeKey);
			if (IsValid(StorageActor))
			{
				StorageActor->Destroy();
			}
		}
		else if (!Subsystem->DiscardedStorageRuntimeKeys.Contains(RuntimeKey))
		{
			Subsystem->DeathDropMap.Add(RuntimeKey, UpdatedStorage);
			if (IsValid(CurrentStorage)) CurrentStorage->Server_Init(UpdatedStorage, StorageSaveId);
			SyncStorageComponents(Subsystem->GetWorld(), StorageSaveId, UpdatedStorage);
		}
		if (UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
		{
			Inventory->FinalizeStorageTransfer(Journal.RecipientUserId, Journal.TransferId);
		}
		if (bStorageRemoved || UpdatedStorage.ItemDatas.IsEmpty() || Journal.bDeposit)
		{
			Subsystem->RewardReadAuthorizedStorageUsers.Remove(RuntimeKey);
		}
		Subsystem->DiscardedStorageRuntimeKeys.Remove(RuntimeKey);
	});
}

void UPlayerStateSubsystem::RecoverPendingStorageTransfer(const FUniqueNetIdRepl& StorageSaveId)
{
	UDeathDropSaveGame* SourceSave = GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
	if (!SourceSave)
	{
		return;
	}
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!Inventory)
	{
		return;
	}

	const TArray<FStorageTransferJournal> Journals = SourceSave->GetPendingTransfers();
	for (const FStorageTransferJournal& Journal : Journals)
	{
		if (!Journal.IsValid())
		{
			continue;
		}
		TWeakObjectPtr<UPlayerStateSubsystem> WeakThis(this);
		Inventory->Server_LoadSaveGame(Journal.RecipientUserId,
			[WeakThis, StorageSaveId, Journal](const bool bLoaded, const bool bSaveNotFound, UBaseSaveGame*)
			{
				UPlayerStateSubsystem* Subsystem = WeakThis.Get();
				if (!Subsystem)
				{
					return;
				}
				if (!bLoaded && !bSaveNotFound)
				{
					// 接收者存档只是暂时加载失败，不能据此判定物品未入包；保留日志等待下次登录恢复。
					UE_LOG(LogTemp, Warning,
						TEXT("储物转移恢复时接收者存档加载失败，保留日志等待恢复。Storage=%d Transfer=%s"),
						Journal.StorageId, *Journal.TransferId);
					return;
				}
				UDeathDropSaveGame* CurrentSourceSave = Subsystem->GetSaveGame<UDeathDropSaveGame>(StorageSaveId);
				FStorageTransferJournal CurrentJournal;
				if (!CurrentSourceSave || !CurrentSourceSave->GetPendingTransfer(Journal.StorageId, CurrentJournal)
					|| CurrentJournal.TransferId != Journal.TransferId)
				{
					return;
				}

				UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
				if (bLoaded && CurrentInventory
					&& CurrentInventory->HasAppliedStorageTransfer(Journal.RecipientUserId, Journal.TransferId))
				{
					const FString RuntimeKey = Subsystem->GetStorageRuntimeKey(StorageSaveId, Journal.StorageId);
					AActor* Actor = Subsystem->StorageActors.FindRef(RuntimeKey).Get();
					UBaseStorageComponent* Storage = IsValid(Actor)
						? Actor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
					Subsystem->FinishStorageTransfer(StorageSaveId, Storage, Journal);
					return;
				}

				// 接收者存档中没有已应用标记，说明物品写入没有完成；保留容器物品并撤销日志。
				if (CurrentSourceSave->CancelPendingTransfer(Journal.StorageId, Journal.TransferId))
				{
					Subsystem->Server_SaveSaveGame(StorageSaveId, CurrentSourceSave, FRobotWriteSaveCallback());
				}
			});
	}
}

FSoftClassPath UPlayerStateSubsystem::GetStorageDropActor(const int32 Type)
{
	if (const UStorageDataAsset* StorageDataAsset = GetStorageDataAsset())
	{
		const FSoftClassPath ConfiguredClass = StorageDataAsset->GetActorClassByType(Type);
		if (ConfiguredClass.IsValid())
		{
			return ConfiguredClass;
		}
	}
	if (Type == UStorageType::GetDeathDropType())
	{
		return FSoftClassPath(ADeathDropActor::StaticClass());
	}
	if (Type == UStorageType::GetStorageType())
	{
		return FSoftClassPath(AStorageActor::StaticClass());
	}
	return FSoftClassPath();
}

int32 UPlayerStateSubsystem::GetStorageActorID()
{
	return StorageActorID++;
}

FString UPlayerStateSubsystem::GetStorageRuntimeKey(const FUniqueNetIdRepl& UserId, const int32 ID) const
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId, GetSlotName());
	return SaveId.IsValid() ? FString::Printf(TEXT("%s|%d"), *SaveId.ToCacheKey(), ID) : FString();
}

void UPlayerStateSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	const auto ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(DeathDropSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UPlayerStateSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UPlayerStateSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerPlayerReady.AddDynamic(this, &UPlayerStateSubsystem::OnServerPlayerReady);
}

void UPlayerStateSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldSaveId;
	Server_LoadSaveGame(WorldSaveId, [this, UserId, WorldSaveId](const bool bWorldLoaded,
		const bool bSaveNotFound, UBaseSaveGame* WorldSaveGame)
	{
		if (!bWorldLoaded)
		{
			EnsureSaveGameAfterLoad(WorldSaveId, bWorldLoaded, bSaveNotFound);
		}
		if (bWorldLoaded && Cast<UDeathDropSaveGame>(WorldSaveGame) != nullptr)
		{
			Init(WorldSaveId);
			RecoverPendingDeathDropCreations(WorldSaveId);
			RecoverPendingStorageTransfer(WorldSaveId);
		}

		Server_LoadSaveGame(UserId, [this, UserId](const bool bPlayerLoaded,
			const bool bSaveNotFound, UBaseSaveGame* PlayerSaveGame)
		{
			if (!bPlayerLoaded)
			{
				EnsureSaveGameAfterLoad(UserId, bPlayerLoaded, bSaveNotFound);
			}
			if (bPlayerLoaded && Cast<UDeathDropSaveGame>(PlayerSaveGame) != nullptr)
			{
				Init(UserId);
			}
			if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			{
				const FUniqueNetIdRepl SharedWorldSaveId;
				ServerSubsystem->CompletePlayerLoad(UserId, DeathDropSaveParticipant,
					GetSaveGame<UDeathDropSaveGame>(UserId) != nullptr
					&& GetSaveGame<UDeathDropSaveGame>(SharedWorldSaveId) != nullptr);
			}
		});
	});
}

void UPlayerStateSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	struct FSavePairState
	{
		int32 Remaining = 2;
		bool bSucceeded = true;
	};
	const TSharedRef<FSavePairState> SaveState = MakeShared<FSavePairState>();
	const auto CompleteOne = [this, UserId, SaveState](const bool bSucceeded)
	{
		SaveState->bSucceeded &= bSucceeded;
		--SaveState->Remaining;
		if (SaveState->Remaining == 0)
		{
			if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			{
				ServerSubsystem->CompletePlayerSave(UserId, DeathDropSaveParticipant, SaveState->bSucceeded);
			}
		}
	};
	ServerSaveGame(UserId, CompleteOne);
	const FUniqueNetIdRepl WorldSaveId;
	ServerSaveGame(WorldSaveId, CompleteOne);
}

void UPlayerStateSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (!bLoadSucceeded)
	{
		return;
	}
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UMechanicalCoreSubsystem* MechanicalCoreSubsystem = GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
	if (!InventorySubsystem || !MechanicalCoreSubsystem)
	{
		return;
	}
	RecoverPendingStorageTransfer(UserId);
	// 让 PlayerDataSubsystem 先同步恢复死亡状态；若角色仍为正式死亡，死亡入口会接管旧事务并等待其完成。
	// 存活角色遗留的事务则在下一帧按世界掉落是否存在执行提交或回滚，避免同一帧重复创建死亡背包。
	GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,
		[this, UserId]()
		{
			for (TActorIterator<ARobotPlayerState> It(GetWorld()); It; ++It)
			{
				ARobotPlayerState* CurrentPlayerState = *It;
				const URobotAbilitySystemComponent* AbilitySystem = CurrentPlayerState
					? CurrentPlayerState->GetRobotAbilitySystemComponent() : nullptr;
				if (CurrentPlayerState && RobotPlayerIdentity::Matches(CurrentPlayerState->GetUniqueId(), UserId)
					&& AbilitySystem && AbilitySystem->DeathState == ERobotDeathState::Death)
				{
					// 正式死亡角色会在天赋清理完成后由死亡入口接管旧事务；此处提前恢复会造成重复死亡箱。
					return;
				}
			}
			UInventorySubsystem* CurrentInventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			UMechanicalCoreSubsystem* CurrentMechanicalCore = GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
			if (!CurrentInventory || !CurrentMechanicalCore)
			{
				return;
			}
			const int32 PendingInventoryId = CurrentInventory->GetPendingDeathDropId(UserId);
			const int32 PendingCoreId = CurrentMechanicalCore->GetPendingDeathDropId(UserId);
			const int32 PendingId = PendingInventoryId != INDEX_NONE ? PendingInventoryId : PendingCoreId;
			if (PendingId != INDEX_NONE && (PendingInventoryId == INDEX_NONE || PendingCoreId == INDEX_NONE
				|| PendingInventoryId == PendingCoreId))
			{
				const bool bUsesWorldSave = PendingInventoryId != INDEX_NONE
					? CurrentInventory->GetPendingDeathDropUsesWorldSave(UserId)
					: CurrentMechanicalCore->GetPendingDeathDropUsesWorldSave(UserId);
				const FUniqueNetIdRepl WorldSaveId;
				const UDeathDropSaveGame* DeathDropSave = GetSaveGame<UDeathDropSaveGame>(
					bUsesWorldSave ? WorldSaveId : UserId);
				const bool bDeathDropExists = DeathDropSave && DeathDropSave->Contains(PendingId);
				if (PendingInventoryId != INDEX_NONE)
				{
					CurrentInventory->RecoverDeathTransfer(UserId, bDeathDropExists,
						[UserId](const bool bRecovered)
						{
							if (!bRecovered)
							{
								UE_LOG(LogTemp, Error, TEXT("死亡掉落背包事务恢复失败，UserId=%s"), *UserId.ToString());
							}
						});
				}
				if (PendingCoreId != INDEX_NONE)
				{
					CurrentMechanicalCore->RecoverDeathTransfer(UserId, bDeathDropExists,
						[UserId](const bool bRecovered)
						{
							if (!bRecovered)
							{
								UE_LOG(LogTemp, Error, TEXT("死亡掉落核心事务恢复失败，UserId=%s"), *UserId.ToString());
							}
						});
				}
			}
			else if (PendingInventoryId != INDEX_NONE || PendingCoreId != INDEX_NONE)
			{
				UE_LOG(LogTemp, Error,
					TEXT("死亡掉落背包与核心事务 ID 不一致，拒绝自动恢复。UserId=%s InventoryId=%d CoreId=%d"),
					*UserId.ToString(), PendingInventoryId, PendingCoreId);
			}
		}));
}

CONFIG_DATA_ASSET(UPlayerStateSubsystem, StorageDataAsset, UStorageDataAsset::GetStorageDataAssetName())
