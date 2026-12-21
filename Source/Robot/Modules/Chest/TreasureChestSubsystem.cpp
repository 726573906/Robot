// Fill out your copyright notice in the Description page of Project Settings.


#include "TreasureChestSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

#include "TreasureChestComponent.h"
#include "Data/TreasureChestSaveGame.h"
#include "Robot/Modules/Container/Data/ContainerConfigDataAsset.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/Data/ItemConfigDataAsset.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "TimerManager.h"

namespace
{
	const FName TreasureChestSaveParticipant(TEXT("TreasureChest"));
	/** 初始宝箱落盘连续失败上限，超过后移除幽灵存档并释放提交锁，等待下次运行重试。 */
	constexpr int32 MaxInitialChestPersistRetries = 60;
}

FString UTreasureChestSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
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

ERobotSaveScope UTreasureChestSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

void UTreasureChestSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UTreasureChestSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerAutoSave.RemoveAll(this);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PendingOpenRecoveryTimer);
		World->GetTimerManager().ClearTimer(PendingTransferRecoveryTimer);
		for (TPair<FString, FTimerHandle>& Pair : InitialChestPersistRetryTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
	}
	InitialChestPersistRetryTimers.Empty();
	InitialChestPersistRetryCounts.Empty();
	RegisteredChests.Empty();
	PendingLoadPlayers.Empty();
	CommittingChestIds.Empty();
	RewardReadLockedChestIds.Empty();
	RewardReadAuthorizedUsers.Empty();
	Super::Deinitialize();
}

void UTreasureChestSubsystem::RegisterChest(UTreasureChestComponent* TreasureChest)
{
	if (!IsValid(TreasureChest) || !TreasureChest->HasAuthority())
	{
		return;
	}
	const FString& ChestId = TreasureChest->GetTreasureChestId();
	if (ChestId.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("世界宝箱缺少 UniqueId，已拒绝注册。Actor=%s"), *GetNameSafe(TreasureChest->GetOwner()));
		return;
	}
	if (const TWeakObjectPtr<UTreasureChestComponent>* Existing = RegisteredChests.Find(ChestId))
	{
		if (Existing->IsValid() && Existing->Get() != TreasureChest)
		{
			UE_LOG(LogTemp, Error, TEXT("检测到重复的世界宝箱 UniqueId=%s，后注册宝箱已禁用。Actor=%s"),
				*ChestId, *GetNameSafe(TreasureChest->GetOwner()));
			return;
		}
	}
	RegisteredChests.Add(ChestId, TreasureChest);
	if (bWorldSaveReady)
	{
		InitializeChest(TreasureChest);
	}
}

void UTreasureChestSubsystem::UnregisterChest(UTreasureChestComponent* TreasureChest)
{
	if (!TreasureChest)
	{
		return;
	}
	const FString& ChestId = TreasureChest->GetTreasureChestId();
	if (const TWeakObjectPtr<UTreasureChestComponent>* Existing = RegisteredChests.Find(ChestId))
	{
		if (Existing->Get() == TreasureChest)
		{
			RegisteredChests.Remove(ChestId);
		}
	}
}

void UTreasureChestSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(TreasureChestSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UTreasureChestSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UTreasureChestSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerAutoSave.AddDynamic(this, &UTreasureChestSubsystem::OnServerAutoSave);
}

void UTreasureChestSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid())
	{
		return;
	}
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		CompletePendingLoads(true);
		return;
	}
	if (bWorldLoadInProgress)
	{
		return;
	}
	bWorldLoadInProgress = true;
	const FUniqueNetIdRepl WorldSaveId;
	Server_LoadSaveGame(WorldSaveId, [this, WorldSaveId](const bool bWasSuccessful,
		const bool bSaveNotFound, UBaseSaveGame* InSaveGame)
	{
		bWorldLoadInProgress = false;
		if (!bWasSuccessful || !Cast<UTreasureChestSaveGame>(InSaveGame))
		{
			EnsureSaveGameAfterLoad(WorldSaveId, bWasSuccessful, bSaveNotFound);
		}
		bWorldSaveReady = bWasSuccessful && Cast<UTreasureChestSaveGame>(InSaveGame) != nullptr
			&& GetSaveGame<UTreasureChestSaveGame>(WorldSaveId) != nullptr;
		if (bWorldSaveReady)
		{
			Init(WorldSaveId);
			RecoverPendingTransfers();
			RecoverPendingOpens();
		}
		CompletePendingLoads(bWorldSaveReady);
	});
}

void UTreasureChestSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldSaveId;
	const UTreasureChestSaveGame* CurrentWorldSave = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	if (!bWorldDirty && CommittingChestIds.IsEmpty()
		&& (!CurrentWorldSave || (CurrentWorldSave->GetPendingTransfers().IsEmpty()
			&& CurrentWorldSave->GetPendingOpens().IsEmpty())))
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, TreasureChestSaveParticipant, true);
		}
		return;
	}
	ServerSaveGame(WorldSaveId, [this, UserId](const bool bSucceeded)
	{
		if (bSucceeded && !HasUncommittedSaveData(FUniqueNetIdRepl()))
		{
			bWorldDirty = false;
		}
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, TreasureChestSaveParticipant, bSucceeded);
		}
	});
}

void UTreasureChestSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const TMap<FString, FUniqueNetIdRepl> Players = PendingLoadPlayers;
	PendingLoadPlayers.Empty();
	if (!ServerSubsystem)
	{
		return;
	}
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		ServerSubsystem->CompletePlayerLoad(Pair.Value, TreasureChestSaveParticipant, bSucceeded);
	}
}

void UTreasureChestSubsystem::OnServerAutoSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldSaveReady || !bWorldDirty) return;
	if (!HasUncommittedSaveData(UserId)) bWorldDirty = false;
}

void UTreasureChestSubsystem::MarkWorldDirty()
{
	bWorldDirty = true;
	MarkSaveDataChanged(FUniqueNetIdRepl());
}

void UTreasureChestSubsystem::OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded)
{
	if (!UserId.IsValid() && bSucceeded && !HasUncommittedSaveData(UserId)) bWorldDirty = false;
}

void UTreasureChestSubsystem::GetTreasureRandomItems(UTreasureChestComponent* TreasureChest, TArray<FItemData>& Items)
{
	if (TreasureChest && !TreasureChest->GetTreasureChestId().IsEmpty())
	{
		FContainerTemplateConfig Template;
		if (UContainerConfigDataAsset* Config = GetContainerConfigDataAsset();
			Config && Config->GetTemplate(TreasureChest->GetTreasureChestId(), Template))
		{
			GetRandomItems(Template.ItemType, Template.MinItems, Template.MaxItems,
				Template.LootRareValue, Items);
		}
	}
}

void UTreasureChestSubsystem::SetChestData(const FTreasureChestData& TreasureChestData,
	const FRobotWriteSaveCallback& Callback)
{
	const FUniqueNetIdRepl WorldSaveId;
	if (bWorldSaveReady && !TreasureChestData.UniqueId.IsEmpty())
	{
		if (UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId))
		{
			FTreasureChestTransferJournal PendingJournal;
			if (!SaveGame->GetPendingTransfer(TreasureChestData.UniqueId, PendingJournal)
				&& !CommittingChestIds.Contains(TreasureChestData.UniqueId)
				&& !RewardReadLockedChestIds.Contains(TreasureChestData.UniqueId))
			{
				SaveGame->SetChestData(TreasureChestData);
				RewardReadAuthorizedUsers.Remove(TreasureChestData.UniqueId);
				MarkWorldDirty();
				Server_SaveSaveGame(WorldSaveId, SaveGame, Callback);
				return;
			}
		}
	}
	if (Callback) Callback(false);
}

bool UTreasureChestSubsystem::GetChestData(const FString& UniqueId, FTreasureChestData& OutData)
{
	const FUniqueNetIdRepl WorldSaveId;
	if (const UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId))
	{
		return SaveGame->GetChestData(UniqueId, OutData);
	}
	return false;
}

FString UTreasureChestSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_TreasureChest);
}

TSubclassOf<UBaseSaveGame> UTreasureChestSubsystem::GetSaveGameClass()
{
	return UTreasureChestSaveGame::StaticClass();
}

void UTreasureChestSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	InitializeRegisteredChests();
}

void UTreasureChestSubsystem::InitializeRegisteredChests()
{
	const TMap<FString, TWeakObjectPtr<UTreasureChestComponent>> Chests = RegisteredChests;
	for (const TPair<FString, TWeakObjectPtr<UTreasureChestComponent>>& Pair : Chests)
	{
		if (UTreasureChestComponent* TreasureChest = Pair.Value.Get())
		{
			InitializeChest(TreasureChest);
		}
		else
		{
			RegisteredChests.Remove(Pair.Key);
		}
	}
}

void UTreasureChestSubsystem::InitializeChest(UTreasureChestComponent* TreasureChest)
{
	if (!bWorldSaveReady || !IsValid(TreasureChest) || !TreasureChest->HasAuthority())
	{
		return;
	}
	const FString& ChestId = TreasureChest->GetTreasureChestId();
	if (ChestId.IsEmpty() || CommittingChestIds.Contains(ChestId))
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	FTreasureChestData ChestData;
	if (GetChestData(ChestId, ChestData))
	{
		TreasureChest->Server_Init(ChestData);
		return;
	}
	if (!TreasureChest->Server_ConsumeInitialData(ChestData))
	{
		ChestData.bDepleted = false;
		GetTreasureRandomItems(TreasureChest, ChestData.ItemDatas);
	}
	ChestData.UniqueId = ChestId;
	ChestData.bDepleted = ChestData.ItemDatas.IsEmpty();
	PersistInitialChest(TreasureChest, ChestData);
}

void UTreasureChestSubsystem::ClearInitialChestPersistRetry(const FString& ChestId)
{
	if (FTimerHandle* Timer = InitialChestPersistRetryTimers.Find(ChestId))
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(*Timer);
		}
		InitialChestPersistRetryTimers.Remove(ChestId);
	}
	InitialChestPersistRetryCounts.Remove(ChestId);
}

void UTreasureChestSubsystem::PersistInitialChest(UTreasureChestComponent* TreasureChest,
	const FTreasureChestData& ChestData)
{
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	if (!SaveGame || !IsValid(TreasureChest) || ChestData.UniqueId.IsEmpty())
	{
		return;
	}
	SaveGame->SetChestData(ChestData);
	CommittingChestIds.Add(ChestData.UniqueId);
	const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	const TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakChest, ChestData](const bool bSaved)
	{
		UTreasureChestSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		if (bSaved)
		{
			Subsystem->CommittingChestIds.Remove(ChestData.UniqueId);
			Subsystem->ClearInitialChestPersistRetry(ChestData.UniqueId);
			if (UTreasureChestComponent* CurrentChest = WeakChest.Get())
			{
				CurrentChest->Server_Init(ChestData);
			}
			return;
		}
		if (!WeakChest.IsValid())
		{
			// Actor 已销毁时不再保留未落盘的幽灵宝箱，也不能永久占用提交锁。
			if (UTreasureChestSaveGame* CurrentSave =
				Subsystem->GetSaveGame<UTreasureChestSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->RemoveChestData(ChestData.UniqueId);
			}
			Subsystem->CommittingChestIds.Remove(ChestData.UniqueId);
			Subsystem->ClearInitialChestPersistRetry(ChestData.UniqueId);
			return;
		}
		const int32 RetryCount = Subsystem->InitialChestPersistRetryCounts.FindOrAdd(ChestData.UniqueId) + 1;
		Subsystem->InitialChestPersistRetryCounts.Add(ChestData.UniqueId, RetryCount);
		if (RetryCount >= MaxInitialChestPersistRetries)
		{
			// 有界重试耗尽：移除未落盘的幽灵存档并释放提交锁，不再重试，等待下次运行重建。
			if (UTreasureChestSaveGame* CurrentSave =
				Subsystem->GetSaveGame<UTreasureChestSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->RemoveChestData(ChestData.UniqueId);
			}
			Subsystem->CommittingChestIds.Remove(ChestData.UniqueId);
			Subsystem->ClearInitialChestPersistRetry(ChestData.UniqueId);
			UE_LOG(LogTemp, Error,
				TEXT("世界宝箱初始存档连续 %d 次落盘失败，已移除幽灵存档并放弃重试。Chest=%s"),
				RetryCount, *ChestData.UniqueId);
			return;
		}
		// 保留同一份已随机/配置好的初始数据并延迟重试，禁止失败后重新随机。
		if (UWorld* World = Subsystem->GetWorld())
		{
			FTimerHandle& RetryHandle = Subsystem->InitialChestPersistRetryTimers.FindOrAdd(ChestData.UniqueId);
			World->GetTimerManager().ClearTimer(RetryHandle);
			World->GetTimerManager().SetTimer(RetryHandle,
				FTimerDelegate::CreateWeakLambda(Subsystem, [Subsystem, WeakChest, ChestData]()
				{
					if (WeakChest.IsValid())
					{
						Subsystem->PersistInitialChest(WeakChest.Get(), ChestData);
						return;
					}
					// 定时器等待期间 Actor 已销毁：移除幽灵存档、释放提交锁并清理重试运行态。
					if (UTreasureChestSaveGame* CurrentSave =
						Subsystem->GetSaveGame<UTreasureChestSaveGame>(FUniqueNetIdRepl()))
					{
						CurrentSave->RemoveChestData(ChestData.UniqueId);
					}
					Subsystem->CommittingChestIds.Remove(ChestData.UniqueId);
					Subsystem->ClearInitialChestPersistRetry(ChestData.UniqueId);
				}), 1.0f, false);
		}
	});
}

bool UTreasureChestSubsystem::BeginRewardReadLock(const FString& ChestId)
{
	const FUniqueNetIdRepl WorldSaveId;
	const UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	FTreasureChestTransferJournal PendingTransfer;
	FTreasureChestOpenJournal PendingOpen;
	if (ChestId.IsEmpty() || RewardReadLockedChestIds.Contains(ChestId)
		|| CommittingChestIds.Contains(ChestId) || !SaveGame
		|| SaveGame->GetPendingTransfer(ChestId, PendingTransfer)
		|| SaveGame->GetPendingOpen(ChestId, PendingOpen))
	{
		return false;
	}
	FTreasureChestData ChestData;
	if (SaveGame->GetChestData(ChestId, ChestData) && !ChestData.RewardReadAuthorizedUserKey.IsEmpty())
	{
		RewardReadAuthorizedUsers.Add(ChestId, ChestData.RewardReadAuthorizedUserKey);
	}
	else
	{
		RewardReadAuthorizedUsers.Remove(ChestId);
	}
	RewardReadLockedChestIds.Add(ChestId);
	return true;
}

void UTreasureChestSubsystem::CompleteRewardRead(const FString& ChestId, const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	if (ChestId.IsEmpty() || !UserId.IsValid() || !RewardReadLockedChestIds.Contains(ChestId))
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
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	FTreasureChestData ChestData;
	if (!SaveGame || !SaveGame->GetChestData(ChestId, ChestData))
	{
		if (Callback) Callback(false);
		return;
	}
	const FString* ExistingKey = RewardReadAuthorizedUsers.Find(ChestId);
	const FString StoredKey = ExistingKey && !ExistingKey->IsEmpty()
		? *ExistingKey : ChestData.RewardReadAuthorizedUserKey;
	if (!StoredKey.IsEmpty() && !RobotPlayerIdentity::MatchesStoredKey(StoredKey, UserId))
	{
		UE_LOG(LogTemp, Warning, TEXT("拒绝非首次读条玩家夺取宝箱领取权：Chest=%s"), *ChestId);
		if (Callback) Callback(false);
		return;
	}
	const FString PreviousStoredKey = ChestData.RewardReadAuthorizedUserKey;
	const FString PreviousRuntimeKey = RewardReadAuthorizedUsers.FindRef(ChestId);
	ChestData.RewardReadAuthorizedUserKey = UserKey;
	SaveGame->SetChestData(ChestData);
	const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, ChestId, UserKey, PreviousStoredKey, PreviousRuntimeKey, Callback](const bool bSaved)
	{
		UTreasureChestSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem)
		{
			if (Callback) Callback(false);
			return;
		}
		if (bSaved)
		{
			Subsystem->RewardReadAuthorizedUsers.Add(ChestId, UserKey);
			if (Callback) Callback(true);
			return;
		}
		if (UTreasureChestSaveGame* CurrentSave =
			Subsystem->GetSaveGame<UTreasureChestSaveGame>(FUniqueNetIdRepl()))
		{
			FTreasureChestData CurrentData;
			if (CurrentSave->GetChestData(ChestId, CurrentData))
			{
				CurrentData.RewardReadAuthorizedUserKey = PreviousStoredKey;
				CurrentSave->SetChestData(CurrentData);
			}
		}
		if (PreviousRuntimeKey.IsEmpty()) Subsystem->RewardReadAuthorizedUsers.Remove(ChestId);
		else Subsystem->RewardReadAuthorizedUsers.Add(ChestId, PreviousRuntimeKey);
		if (Callback) Callback(false);
	});
}

void UTreasureChestSubsystem::EndRewardReadLock(const FString& ChestId)
{
	RewardReadLockedChestIds.Remove(ChestId);
}

bool UTreasureChestSubsystem::IsRewardReadLocked(const FString& ChestId) const
{
	return !ChestId.IsEmpty() && RewardReadLockedChestIds.Contains(ChestId);
}

bool UTreasureChestSubsystem::Server_RemoveChest(const FString& UniqueId)
{
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !bWorldSaveReady || UniqueId.IsEmpty()
		|| CommittingChestIds.Contains(UniqueId) || RewardReadLockedChestIds.Contains(UniqueId))
	{
		return false;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		return false;
	}
	FTreasureChestTransferJournal Transfer;
	FTreasureChestOpenJournal Open;
	if (SaveGame->GetPendingTransfer(UniqueId, Transfer) || SaveGame->GetPendingOpen(UniqueId, Open))
	{
		return false;
	}
	FTreasureChestData RemovedData;
	if (!SaveGame->GetChestData(UniqueId, RemovedData))
	{
		return false;
	}
	const TWeakObjectPtr<UTreasureChestComponent> RemovedComponent = RegisteredChests.FindRef(UniqueId);
	const FString PreviousAuthorizedUser = RewardReadAuthorizedUsers.FindRef(UniqueId);
	RegisteredChests.Remove(UniqueId);
	RewardReadAuthorizedUsers.Remove(UniqueId);
	SaveGame->RemoveChestData(UniqueId);
	MarkWorldDirty();
	CommittingChestIds.Add(UniqueId);
	const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, RemovedComponent, UniqueId, RemovedData, PreviousAuthorizedUser](const bool bSaved)
	{
		UTreasureChestSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		Subsystem->CommittingChestIds.Remove(UniqueId);
		if (bSaved) return;
		if (UTreasureChestSaveGame* CurrentSave =
			Subsystem->GetSaveGame<UTreasureChestSaveGame>(FUniqueNetIdRepl()))
		{
			CurrentSave->SetChestData(RemovedData);
		}
		if (RemovedComponent.IsValid())
		{
			Subsystem->RegisteredChests.Add(UniqueId, RemovedComponent);
			RemovedComponent->Server_Init(RemovedData);
		}
		if (!PreviousAuthorizedUser.IsEmpty())
		{
			Subsystem->RewardReadAuthorizedUsers.Add(UniqueId, PreviousAuthorizedUser);
		}
	});
	return true;
}

bool UTreasureChestSubsystem::Server_TakeItem(UTreasureChestComponent* TreasureChest, ARobotPlayerState* Picker,
	const int32 Slot, const int64 Count)
{
	const FString ChestId = IsValid(TreasureChest) ? TreasureChest->GetTreasureChestId() : FString();
	if (!bWorldSaveReady || !IsValid(TreasureChest) || !IsValid(Picker) || !Picker->HasAuthority()
		|| !TreasureChest->Server_IsInitialized()
		|| !TreasureChest->Server_IsWithinAccessRange(Picker->GetPawn())
		|| Slot < 0 || Count <= 0
		|| RewardReadLockedChestIds.Contains(ChestId))
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	const UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SourceSave = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId)
		|| !InventorySubsystem || !SourceSave || CommittingChestIds.Contains(ChestId))
	{
		return false;
	}
	FTreasureChestTransferJournal ExistingJournal;
	if (SourceSave->GetPendingTransfer(ChestId, ExistingJournal))
	{
		return false;
	}
	FTreasureChestData SourceData;
	if (!SourceSave->GetChestData(ChestId, SourceData) || !SourceData.bOpened || SourceData.bDepleted)
	{
		return false;
	}
	const FString* RuntimeAuthorizedUser = RewardReadAuthorizedUsers.Find(ChestId);
	if (SourceData.RewardReadAuthorizedUserKey.IsEmpty()
		|| !RobotPlayerIdentity::MatchesStoredKey(SourceData.RewardReadAuthorizedUserKey, PickerUserId)
		|| (RuntimeAuthorizedUser && !RobotPlayerIdentity::MatchesStoredKey(*RuntimeAuthorizedUser, PickerUserId)))
	{
		return false;
	}
	const FItemData* SourceItem = SourceData.ItemDatas.FindByPredicate([Slot](const FItemData& Item)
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
	if (!PickerInventory || !PickerInventory->Server_CheckSlotForItem(SourceItem->ItemId, SourceItem->Value,
		Count, ValidatedCount, TargetSlot)
		|| ValidatedCount != Count || TargetSlot < 0)
	{
		return false;
	}
	SourceData.bOpened = true;
	SourceSave->SetChestData(SourceData);
	TreasureChest->Server_Init(SourceData);

	FTreasureChestTransferJournal Journal;
	Journal.TransferId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.ChestId = ChestId;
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

	TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
	Server_SaveSaveGame(WorldSaveId, SourceSave,
		[WeakThis, WeakChest, WorldSaveId, Journal](const bool bJournalSaved)
		{
			UTreasureChestSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UTreasureChestSaveGame* CurrentSource = Subsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
			if (!bJournalSaved || !CurrentSource)
			{
				if (CurrentSource)
				{
					CurrentSource->CancelPendingTransfer(Journal.ChestId, Journal.TransferId);
				}
				return;
			}
			UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			if (!Inventory)
			{
				CurrentSource->CancelPendingTransfer(Journal.ChestId, Journal.TransferId);
				Subsystem->Server_SaveSaveGame(WorldSaveId, CurrentSource, FRobotWriteSaveCallback());
				return;
			}
			FItemData TransferItem;
			TransferItem.Slot = Journal.TargetSlot;
			TransferItem.ItemId = Journal.ItemId;
			TransferItem.Count = Journal.Count;
			TransferItem.Value = Journal.Value;
			TransferItem.AttributeValues = Journal.AttributeValues;
			Inventory->ApplyStorageTransfer(Journal.RecipientUserId, Journal.TransferId, Journal.TargetSlot, TransferItem,
				[WeakThis, WeakChest, WorldSaveId, Journal, TransferItem](const bool bInventorySaved)
				{
					UTreasureChestSubsystem* InnerSubsystem = WeakThis.Get();
					if (!InnerSubsystem)
					{
						return;
					}
					if (bInventorySaved)
					{
						InnerSubsystem->FinishTransfer(WeakChest.Get(), Journal);
						return;
					}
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
						UE_LOG(LogTemp, Error, TEXT("宝箱转移的接收者存档失败且无法回滚，保留事务等待恢复。TransferId=%s"),
							*Journal.TransferId);
						return;
					}
					if (UTreasureChestSaveGame* CurrentSource = InnerSubsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId))
					{
						if (CurrentSource->CancelPendingTransfer(Journal.ChestId, Journal.TransferId))
						{
							InnerSubsystem->Server_SaveSaveGame(WorldSaveId, CurrentSource, FRobotWriteSaveCallback());
						}
					}
				});
		});
	return true;
}

bool UTreasureChestSubsystem::Server_OpenChest(UTreasureChestComponent* TreasureChest, ARobotPlayerState* Picker,
	const FRobotWriteSaveCallback& Callback)
{
	if (!bWorldSaveReady || !IsValid(TreasureChest) || !IsValid(Picker) || !Picker->HasAuthority()
		|| !TreasureChest->Server_IsInitialized() || !TreasureChest->Server_IsWithinAccessRange(Picker->GetPawn())
		|| RewardReadLockedChestIds.Contains(TreasureChest->GetTreasureChestId()))
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	const UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId) || !SaveGame)
	{
		return false;
	}
	FTreasureChestData ChestData;
	if (!SaveGame->GetChestData(TreasureChest->GetTreasureChestId(), ChestData))
	{
		return false;
	}
	if (ChestData.bOpened)
	{
		if (!ChestData.RewardReadAuthorizedUserKey.IsEmpty()
			&& !RobotPlayerIdentity::MatchesStoredKey(ChestData.RewardReadAuthorizedUserKey, PickerUserId))
		{
			return false;
		}
		if (Callback) Callback(true);
		return true;
	}
	FTreasureChestOpenJournal ExistingOpen;
	if (SaveGame->GetPendingOpen(ChestData.UniqueId, ExistingOpen)
		|| CommittingChestIds.Contains(ChestData.UniqueId))
	{
		return false;
	}
	FText FailureReason;
	if (!TreasureChest->Server_CheckOpenRequirements(Picker, FailureReason))
	{
		return false;
	}
	FTreasureChestOpenItemRequirement Requirement;
	if (TreasureChest->Server_GetOpenItemRequirement(Picker, Requirement)
		&& Requirement.bConsumeOnOpen)
	{
		UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
		UInventoryComponent* Inventory = Picker->GetComponentByClass<UInventoryComponent>();
		if (!InventorySubsystem || !Inventory || Requirement.ItemId.IsEmpty() || Requirement.Count <= 0)
		{
			return false;
		}
		if (Inventory->Server_GetItemCount(Requirement.ItemId) < Requirement.Count)
		{
			return false;
		}
		FTreasureChestOpenJournal Journal;
		Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
		Journal.ChestId = ChestData.UniqueId;
		Journal.UserId = PickerUserId;
		Journal.ItemId = Requirement.ItemId;
		Journal.Count = Requirement.Count;
		if (!SaveGame->BeginOpen(Journal))
		{
			return false;
		}
		CommittingChestIds.Add(Journal.ChestId);
		const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
		const TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
		Server_SaveSaveGame(WorldSaveId, SaveGame,
			[WeakThis, WeakChest, WorldSaveId, Journal, Callback](const bool bPrepared)
			{
				UTreasureChestSubsystem* Subsystem = WeakThis.Get();
				UTreasureChestSaveGame* CurrentSave = Subsystem
					? Subsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId) : nullptr;
				if (!Subsystem || !CurrentSave)
				{
					return;
				}
				if (!bPrepared)
				{
					CurrentSave->CancelPendingOpen(Journal.ChestId, Journal.TransactionId);
					Subsystem->CommittingChestIds.Remove(Journal.ChestId);
					if (Callback) Callback(false);
					return;
				}
				UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()
					->GetSubsystem<UInventorySubsystem>();
				if (!CurrentInventory)
				{
					Subsystem->CancelOpen(Journal, Callback);
					return;
				}
				FItemData KeyChange;
				KeyChange.Slot = INDEX_NONE;
				KeyChange.ItemId = Journal.ItemId;
				KeyChange.Count = -Journal.Count;
				TArray<FItemData> KeyChanges;
				KeyChanges.Add(KeyChange);
				CurrentInventory->ApplyInventoryBatchTransaction(Journal.UserId, Journal.TransactionId,
					KeyChanges,
					[WeakThis, WeakChest, Journal, Callback](const bool bInventorySaved)
					{
						if (UTreasureChestSubsystem* Inner = WeakThis.Get())
						{
							if (bInventorySaved) Inner->FinishOpen(WeakChest.Get(), Journal, Callback);
							else Inner->CancelOpen(Journal, Callback);
						}
					});
			});
		return true;
	}
	const FTreasureChestData OriginalData = ChestData;
	ChestData.bOpened = true;
	SaveGame->SetChestData(ChestData);
	TreasureChest->Server_Init(ChestData);
	CommittingChestIds.Add(ChestData.UniqueId);
	const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	const TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakChest, WorldSaveId, OriginalData, Callback](const bool bSaved)
		{
			if (UTreasureChestSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->CommittingChestIds.Remove(OriginalData.UniqueId);
				if (!bSaved)
				{
					if (UTreasureChestSaveGame* CurrentSave =
						Subsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId))
					{
						CurrentSave->SetChestData(OriginalData);
					}
					if (UTreasureChestComponent* CurrentChest = WeakChest.Get())
					{
						CurrentChest->Server_Init(OriginalData);
					}
				}
				if (Callback) Callback(bSaved);
			}
		});
	return true;
}

bool UTreasureChestSubsystem::Server_PutItem(UTreasureChestComponent* TreasureChest, ARobotPlayerState* Picker,
	const int32 InventorySlot, const int32 StorageSlot, const int64 Count)
{
	if (!bWorldSaveReady || !IsValid(TreasureChest) || !IsValid(Picker) || !Picker->HasAuthority()
		|| !TreasureChest->Server_IsInitialized() || !TreasureChest->Server_IsWithinAccessRange(Picker->GetPawn())
		|| InventorySlot < 0 || StorageSlot < 0 || Count <= 0
		|| RewardReadLockedChestIds.Contains(TreasureChest->GetTreasureChestId()))
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	const UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SourceSave = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	const FString ChestId = TreasureChest->GetTreasureChestId();
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId)
		|| !InventorySubsystem || !SourceSave || CommittingChestIds.Contains(ChestId))
	{
		return false;
	}
	FTreasureChestTransferJournal ExistingJournal;
	if (SourceSave->GetPendingTransfer(ChestId, ExistingJournal))
	{
		return false;
	}
	FTreasureChestData SourceData;
	if (!SourceSave->GetChestData(ChestId, SourceData) || !SourceData.bOpened)
	{
		return false;
	}
	UInventoryComponent* PickerInventory = Picker->GetComponentByClass<UInventoryComponent>();
	if (!PickerInventory)
	{
		return false;
	}
	TArray<FItemData> PlayerItems;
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
	if (!TreasureChest->Server_CheckSlotForItem(SourceItem->ItemId, SourceItem->Value, Count,
		ValidatedCount, ValidatedSlot, StorageSlot)
		|| ValidatedCount != Count || ValidatedSlot != StorageSlot)
	{
		return false;
	}
	const FItemData* ExistingChestItem = SourceData.ItemDatas.FindByPredicate([StorageSlot](const FItemData& Item)
	{
		return Item.Slot == StorageSlot;
	});
	if (ExistingChestItem
		&& (!ExistingChestItem->ItemId.Equals(SourceItem->ItemId, ESearchCase::CaseSensitive)
			|| ExistingChestItem->Value != SourceItem->Value
			|| !ExistingChestItem->AttributeValues.OrderIndependentCompareEqual(SourceItem->AttributeValues)))
	{
		return false;
	}

	FTreasureChestTransferJournal Journal;
	Journal.TransferId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.ChestId = ChestId;
	Journal.SourceSlot = InventorySlot;
	Journal.TargetSlot = StorageSlot;
	Journal.ItemId = SourceItem->ItemId;
	Journal.Count = Count;
	Journal.Value = SourceItem->Value;
	Journal.AttributeValues = SourceItem->AttributeValues;
	Journal.RecipientUserId = PickerUserId;
	Journal.bDeposit = true;
	if (!SourceSave->BeginTransfer(Journal))
	{
		return false;
	}

	TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
	Server_SaveSaveGame(WorldSaveId, SourceSave,
		[WeakThis, WeakChest, WorldSaveId, Journal](const bool bJournalSaved)
		{
			UTreasureChestSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UTreasureChestSaveGame* CurrentSource = Subsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
			if (!bJournalSaved || !CurrentSource)
			{
				if (CurrentSource)
				{
					CurrentSource->CancelPendingTransfer(Journal.ChestId, Journal.TransferId);
				}
				return;
			}
			UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			if (!Inventory)
			{
				CurrentSource->CancelPendingTransfer(Journal.ChestId, Journal.TransferId);
				Subsystem->Server_SaveSaveGame(WorldSaveId, CurrentSource, FRobotWriteSaveCallback());
				return;
			}
			FItemData InventoryDeduction;
			InventoryDeduction.Slot = Journal.SourceSlot;
			InventoryDeduction.ItemId = Journal.ItemId;
			InventoryDeduction.Count = -Journal.Count;
			InventoryDeduction.Value = Journal.Value;
			InventoryDeduction.AttributeValues = Journal.AttributeValues;
			Inventory->ApplyInventoryTransaction(Journal.RecipientUserId, Journal.TransferId, Journal.SourceSlot,
				InventoryDeduction,
				[WeakThis, WeakChest, WorldSaveId, Journal](const bool bInventorySaved)
				{
					UTreasureChestSubsystem* InnerSubsystem = WeakThis.Get();
					if (!InnerSubsystem)
					{
						return;
					}
					if (bInventorySaved)
					{
						InnerSubsystem->FinishTransfer(WeakChest.Get(), Journal);
						return;
					}
					if (UTreasureChestSaveGame* CurrentSourceSave = InnerSubsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId))
					{
						if (CurrentSourceSave->CancelPendingTransfer(Journal.ChestId, Journal.TransferId))
						{
							InnerSubsystem->Server_SaveSaveGame(WorldSaveId, CurrentSourceSave, FRobotWriteSaveCallback());
						}
					}
				}, true);
		});
	return true;
}

void UTreasureChestSubsystem::FinishTransfer(UTreasureChestComponent* TreasureChest,
	const FTreasureChestTransferJournal& Journal)
{
	if (CommittingChestIds.Contains(Journal.ChestId))
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SourceSave = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	FTreasureChestData OriginalData;
	FTreasureChestData UpdatedData;
	if (!SourceSave || !SourceSave->GetChestData(Journal.ChestId, OriginalData)
		|| !SourceSave->CommitPendingTransfer(Journal.ChestId, Journal.TransferId, UpdatedData))
	{
		return;
	}
	if (UpdatedData.bDepleted || Journal.bDeposit)
	{
		UpdatedData.RewardReadAuthorizedUserKey.Empty();
		SourceSave->SetChestData(UpdatedData);
	}
	CommittingChestIds.Add(Journal.ChestId);
	TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
	Server_SaveSaveGame(WorldSaveId, SourceSave,
		[WeakThis, WeakChest, OriginalData, UpdatedData, Journal](const bool bSourceSaved)
		{
			UTreasureChestSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			Subsystem->CommittingChestIds.Remove(Journal.ChestId);
			if (!bSourceSaved)
			{
				const FUniqueNetIdRepl SharedWorldSaveId;
				if (UTreasureChestSaveGame* CurrentSource = Subsystem->GetSaveGame<UTreasureChestSaveGame>(SharedWorldSaveId))
				{
					CurrentSource->RestoreFailedCommit(OriginalData, Journal);
				}
				return;
			}

			UTreasureChestComponent* CurrentChest = WeakChest.Get();
			if (!CurrentChest)
			{
				CurrentChest = Subsystem->RegisteredChests.FindRef(Journal.ChestId).Get();
			}
			if (IsValid(CurrentChest))
			{
				CurrentChest->Server_Init(UpdatedData);
			}
			if (UpdatedData.bDepleted || Journal.bDeposit)
			{
				Subsystem->RewardReadAuthorizedUsers.Remove(Journal.ChestId);
			}
			if (UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
			{
				Inventory->FinalizeStorageTransfer(Journal.RecipientUserId, Journal.TransferId);
			}
		});
}

void UTreasureChestSubsystem::FinishOpen(UTreasureChestComponent* TreasureChest,
	const FTreasureChestOpenJournal& Journal, const FRobotWriteSaveCallback& Callback)
{
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	FTreasureChestOpenJournal CurrentJournal;
	FTreasureChestData OriginalData;
	FTreasureChestData UpdatedData;
	if (!SaveGame || !SaveGame->GetPendingOpen(Journal.ChestId, CurrentJournal)
		|| CurrentJournal.TransactionId != Journal.TransactionId
		|| !SaveGame->GetChestData(Journal.ChestId, OriginalData)
		|| !SaveGame->CommitPendingOpen(Journal.ChestId, Journal.TransactionId, UpdatedData))
	{
		CommittingChestIds.Remove(Journal.ChestId);
		if (Callback) Callback(false);
		return;
	}
	const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	const TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakChest, WorldSaveId, Journal, OriginalData, UpdatedData, Callback](const bool bSaved)
		{
			UTreasureChestSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem) return;
			UTreasureChestSaveGame* CurrentSave =
				Subsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
			if (!bSaved)
			{
				if (CurrentSave) CurrentSave->RestoreFailedOpenCommit(OriginalData, Journal);
				Subsystem->CommittingChestIds.Remove(Journal.ChestId);
				Subsystem->SchedulePendingOpenRecovery();
				if (Callback) Callback(false);
				return;
			}
			UTreasureChestComponent* CurrentChest = WeakChest.Get();
			if (!CurrentChest)
			{
				CurrentChest = Subsystem->RegisteredChests.FindRef(Journal.ChestId).Get();
			}
			if (CurrentChest) CurrentChest->Server_Init(UpdatedData);
			Subsystem->CommittingChestIds.Remove(Journal.ChestId);
			if (UInventorySubsystem* Inventory = Subsystem->GetGameInstance()
				->GetSubsystem<UInventorySubsystem>())
			{
				Inventory->FinalizeInventoryTransaction(Journal.UserId, Journal.TransactionId);
			}
			if (Callback) Callback(true);
		});
}

void UTreasureChestSubsystem::CancelOpen(const FTreasureChestOpenJournal& Journal,
	const FRobotWriteSaveCallback& Callback)
{
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	FTreasureChestData OriginalData;
	if (!SaveGame || !SaveGame->GetChestData(Journal.ChestId, OriginalData)
		|| !SaveGame->CancelPendingOpen(Journal.ChestId, Journal.TransactionId))
	{
		CommittingChestIds.Remove(Journal.ChestId);
		if (Callback) Callback(false);
		return;
	}
	const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, Journal, OriginalData, Callback](const bool bSaved)
		{
			if (UTreasureChestSubsystem* Subsystem = WeakThis.Get())
			{
				if (!bSaved)
				{
					if (UTreasureChestSaveGame* CurrentSave =
						Subsystem->GetSaveGame<UTreasureChestSaveGame>(FUniqueNetIdRepl()))
					{
						CurrentSave->RestoreFailedOpenCommit(OriginalData, Journal);
					}
					Subsystem->SchedulePendingOpenRecovery();
				}
				Subsystem->CommittingChestIds.Remove(Journal.ChestId);
				if (Callback) Callback(false);
			}
		});
}

void UTreasureChestSubsystem::RecoverPendingOpens()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PendingOpenRecoveryTimer);
	}
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SaveGame = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!SaveGame || !Inventory) return;
	for (const FTreasureChestOpenJournal& Journal : SaveGame->GetPendingOpens())
	{
		if (!Journal.IsValid() || CommittingChestIds.Contains(Journal.ChestId)) continue;
		CommittingChestIds.Add(Journal.ChestId);
		const TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
		Inventory->Server_LoadSaveGame(Journal.UserId,
			[WeakThis, Journal](const bool bLoaded, UBaseSaveGame*)
			{
				UTreasureChestSubsystem* Subsystem = WeakThis.Get();
				if (!Subsystem) return;
				if (!bLoaded)
				{
					Subsystem->CommittingChestIds.Remove(Journal.ChestId);
					Subsystem->SchedulePendingOpenRecovery();
					return;
				}
				UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()
					->GetSubsystem<UInventorySubsystem>();
				if (CurrentInventory
					&& CurrentInventory->HasAppliedInventoryTransaction(
						Journal.UserId, Journal.TransactionId))
				{
					Subsystem->FinishOpen(
						Subsystem->RegisteredChests.FindRef(Journal.ChestId).Get(), Journal);
				}
				else
				{
					Subsystem->CancelOpen(Journal);
				}
			});
	}
}

void UTreasureChestSubsystem::SchedulePendingOpenRecovery()
{
	UWorld* World = GetWorld();
	if (!World || World->GetTimerManager().IsTimerActive(PendingOpenRecoveryTimer))
	{
		return;
	}
	World->GetTimerManager().SetTimer(PendingOpenRecoveryTimer, this,
		&UTreasureChestSubsystem::RecoverPendingOpens, 1.0f, false);
}

void UTreasureChestSubsystem::SchedulePendingTransferRecovery()
{
	UWorld* World = GetWorld();
	if (!World || World->GetTimerManager().IsTimerActive(PendingTransferRecoveryTimer))
	{
		return;
	}
	World->GetTimerManager().SetTimer(PendingTransferRecoveryTimer, this,
		&UTreasureChestSubsystem::RecoverPendingTransfers, 1.0f, false);
}

void UTreasureChestSubsystem::RecoverPendingTransfers()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PendingTransferRecoveryTimer);
	}
	const FUniqueNetIdRepl WorldSaveId;
	UTreasureChestSaveGame* SourceSave = GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!SourceSave || !Inventory)
	{
		return;
	}
	const TArray<FTreasureChestTransferJournal> Journals = SourceSave->GetPendingTransfers();
	for (const FTreasureChestTransferJournal& Journal : Journals)
	{
		if (!Journal.IsValid())
		{
			continue;
		}
		TWeakObjectPtr<UTreasureChestSubsystem> WeakThis(this);
		Inventory->Server_LoadSaveGame(Journal.RecipientUserId,
			[WeakThis, WorldSaveId, Journal](const bool bLoaded, const bool bSaveNotFound, UBaseSaveGame*)
			{
				UTreasureChestSubsystem* Subsystem = WeakThis.Get();
				if (!Subsystem)
				{
					return;
				}
				if (!bLoaded && !bSaveNotFound)
				{
					// 接收者存档只是暂时加载失败，不能据此判定物品未入包，保留源日志等待重试。
					UE_LOG(LogTemp, Warning,
						TEXT("宝箱转移恢复时接收者存档加载失败，保留日志等待重试。Chest=%s Transfer=%s"),
						*Journal.ChestId, *Journal.TransferId);
					Subsystem->SchedulePendingTransferRecovery();
					return;
				}
				UTreasureChestSaveGame* CurrentSource = Subsystem->GetSaveGame<UTreasureChestSaveGame>(WorldSaveId);
				FTreasureChestTransferJournal CurrentJournal;
				if (!CurrentSource || !CurrentSource->GetPendingTransfer(Journal.ChestId, CurrentJournal)
					|| CurrentJournal.TransferId != Journal.TransferId)
				{
					return;
				}
				UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
				if (bLoaded && CurrentInventory
					&& CurrentInventory->HasAppliedStorageTransfer(Journal.RecipientUserId, Journal.TransferId))
				{
					Subsystem->FinishTransfer(Subsystem->RegisteredChests.FindRef(Journal.ChestId).Get(), Journal);
					return;
				}
				if (CurrentSource->CancelPendingTransfer(Journal.ChestId, Journal.TransferId))
				{
					Subsystem->Server_SaveSaveGame(WorldSaveId, CurrentSource, FRobotWriteSaveCallback());
				}
			});
	}
}

float UTreasureChestSubsystem::GetRewardReadSecondsByItemId(const FString& ItemId)
{
	if (ItemId.IsEmpty())
	{
		return 0.0f;
	}
	if (const UItemConfigDataAsset* ItemDataAsset = GetItemConfigDataAsset())
	{
		return ItemDataAsset->GetRewardReadSecondsByItemId(ItemId);
	}
	return 0.0f;
}

void UTreasureChestSubsystem::GetRandomItems(FName Type, int32 MinItems, int32 MaxItems, int32 RareValue, TArray<FItemData>& Items)
{
	if (UItemConfigDataAsset* ItemDataAsset = GetItemConfigDataAsset())
	{
		ItemDataAsset->GetRandomItemsByType(Type, MinItems, MaxItems, RareValue, Items);
	}
}

CONFIG_DATA_ASSET(UTreasureChestSubsystem, ItemConfigDataAsset, UItemConfigDataAsset::GetItemConfigDataAssetName())
CONFIG_DATA_ASSET(UTreasureChestSubsystem, ContainerConfigDataAsset, UContainerConfigDataAsset::GetContainerConfigDataAssetName())
