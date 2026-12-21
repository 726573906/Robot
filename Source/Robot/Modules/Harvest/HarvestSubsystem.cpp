#include "HarvestSubsystem.h"

#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Harvest/SaveGame/HarvestSaveGame.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "TimerManager.h"

namespace
{
	const FName HarvestSaveParticipant(TEXT("Harvest"));
}

void UHarvestSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UHarvestSubsystem::Deinitialize()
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
		World->GetTimerManager().ClearTimer(PendingLoadTimer);
	}
	PendingLoadPlayers.Empty();
	ActiveResourceTransactions.Empty();
	RecoveringUsers.Empty();
	bWorldLoadInProgress = false;
	bWorldSaveReady = false;
	bWorldDirty = false;
	Super::Deinitialize();
}

FString UHarvestSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid())
	{
		return Super::GetSaveOwnerKey(UserId);
	}
	const UGameInstance* GameInstance = GetGameInstance();
	const UWorldContextSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UWorldContextSubsystem>() : nullptr;
	const FString WorldNamespace = Session ? Session->GetWorldSaveNamespace() : FString();
	return WorldNamespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *WorldNamespace);
}

ERobotSaveScope UHarvestSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString UHarvestSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_Harvest);
}

TSubclassOf<UBaseSaveGame> UHarvestSubsystem::GetSaveGameClass()
{
	return UHarvestSaveGame::StaticClass();
}

FString UHarvestSubsystem::MakeResourceKey(const FString& ResourceInstanceId, const FString& RewardKey)
{
	return ResourceInstanceId + TEXT("|") + RewardKey;
}

bool UHarvestSubsystem::RefreshResourceState(const FString& ResourceKey, const int32 MaxUses,
	const int64 RespawnSeconds)
{
	UHarvestSaveGame* SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
	if (!bWorldSaveReady || !SaveGame || ResourceKey.IsEmpty() || MaxUses <= 0 || RespawnSeconds < 0)
	{
		return false;
	}
	FHarvestResourceSaveData* State = SaveGame->Resources.Find(ResourceKey);
	if (!State)
	{
		State = &SaveGame->Resources.Add(ResourceKey);
		State->RemainingUses = MaxUses;
		State->RespawnAtUnixSeconds = 0;
		MarkWorldDirty();
	}
	else if (State->RemainingUses <= 0 && State->RespawnAtUnixSeconds > 0
		&& State->RespawnAtUnixSeconds <= FDateTime::UtcNow().ToUnixTimestamp())
	{
		State->RemainingUses = MaxUses;
		State->RespawnAtUnixSeconds = 0;
		MarkWorldDirty();
	}
	State->RemainingUses = FMath::Clamp(State->RemainingUses, 0, MaxUses);
	return true;
}

bool UHarvestSubsystem::CanConsumeResource(const FString& ResourceInstanceId, const FString& RewardKey,
	const int32 MaxUses, const int64 RespawnSeconds)
{
	const FString ResourceKey = MakeResourceKey(ResourceInstanceId, RewardKey);
	const UHarvestSaveGame* SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
	bool bHasPendingTransaction = false;
	if (SaveGame)
	{
		for (const TPair<FString, FHarvestTransactionJournal>& Pair : SaveGame->PendingTransactions)
		{
			if (Pair.Value.ResourceKey == ResourceKey)
			{
				bHasPendingTransaction = true;
				break;
			}
		}
	}
	if (ActiveResourceTransactions.Contains(ResourceKey) || bHasPendingTransaction
		|| !RefreshResourceState(ResourceKey, MaxUses, RespawnSeconds))
	{
		return false;
	}
	SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
	const FHarvestResourceSaveData* State = SaveGame ? SaveGame->Resources.Find(ResourceKey) : nullptr;
	return State && State->RemainingUses > 0;
}

void UHarvestSubsystem::ConsumeResourceTransactional(const FUniqueNetIdRepl& UserId,
	const FString& ResourceInstanceId, const FString& RewardKey, const int32 MaxUses,
	const int64 RespawnSeconds, const FString& RewardItemId, const int64 RewardCount,
	const int32 RewardValue, const int32 TargetSlot, const FRobotWriteSaveCallback& Callback)
{
	const FString ResourceKey = MakeResourceKey(ResourceInstanceId, RewardKey);
	UHarvestSaveGame* SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
	if (!UserId.IsValid() || RewardItemId.IsEmpty() || RewardCount <= 0 || TargetSlot < 0
		|| !CanConsumeResource(ResourceInstanceId, RewardKey, MaxUses, RespawnSeconds) || !SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	FHarvestResourceSaveData& State = SaveGame->Resources.FindChecked(ResourceKey);
	FHarvestTransactionJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.UserKey = RobotPlayerIdentity::MakeKey(UserId);
	Journal.ResourceKey = ResourceKey;
	Journal.PreviousResourceState = State;
	Journal.RewardItemId = RewardItemId;
	Journal.RewardCount = RewardCount;
	Journal.RewardValue = RewardValue;
	Journal.TargetSlot = TargetSlot;
	--State.RemainingUses;
	if (State.RemainingUses <= 0)
	{
		State.RemainingUses = 0;
		State.RespawnAtUnixSeconds = RespawnSeconds > 0
			? FDateTime::UtcNow().ToUnixTimestamp() + RespawnSeconds : 0;
	}
	Journal.CommittedResourceState = State;
	SaveGame->PendingTransactions.Add(Journal.TransactionId, Journal);
	ActiveResourceTransactions.Add(ResourceKey);
	MarkWorldDirty();
	const FString TransactionId = Journal.TransactionId;
	const TWeakObjectPtr<UHarvestSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, UserId, TransactionId, ResourceKey, Callback](const bool bSucceeded)
		{
			UHarvestSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				if (Callback) Callback(false);
				return;
			}
			if (!bSucceeded)
			{
				if (UHarvestSaveGame* CurrentSave =
					Subsystem->GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()))
				{
					if (const FHarvestTransactionJournal* CurrentJournal =
						CurrentSave->PendingTransactions.Find(TransactionId))
					{
						CurrentSave->Resources.Add(ResourceKey, CurrentJournal->PreviousResourceState);
					}
					CurrentSave->PendingTransactions.Remove(TransactionId);
				}
				Subsystem->ActiveResourceTransactions.Remove(ResourceKey);
				if (Callback) Callback(false);
				return;
			}
			Subsystem->ProcessTransaction(UserId, TransactionId, Callback);
		});
}

void UHarvestSubsystem::ProcessTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UHarvestSaveGame* SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
	FHarvestTransactionJournal* Journal = SaveGame
		? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Journal || !Inventory || !RobotPlayerIdentity::MatchesStoredKey(Journal->UserKey, UserId))
	{
		if (Callback) Callback(false);
		return;
	}
	ActiveResourceTransactions.Add(Journal->ResourceKey);
	if (Journal->Phase == EHarvestTransactionPhase::InventoryCommitted)
	{
		FinishTransaction(UserId, TransactionId, Callback);
		return;
	}
	const TWeakObjectPtr<UHarvestSubsystem> WeakThis(this);
	Inventory->ApplyInventoryTransaction(UserId, TransactionId, Journal->TargetSlot,
		Journal->RewardItemId, Journal->RewardCount, Journal->RewardValue,
		[WeakThis, UserId, TransactionId, Callback](const bool bInventorySaved)
		{
			UHarvestSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				if (Callback) Callback(false);
				return;
			}
			if (!bInventorySaved)
			{
				Subsystem->RollbackPreparedTransaction(UserId, TransactionId, Callback);
				return;
			}
			UHarvestSaveGame* CurrentSave =
				Subsystem->GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
			FHarvestTransactionJournal* CurrentJournal = CurrentSave
				? CurrentSave->PendingTransactions.Find(TransactionId) : nullptr;
			if (!CurrentSave || !CurrentJournal)
			{
				if (Callback) Callback(false);
				return;
			}
			CurrentJournal->Phase = EHarvestTransactionPhase::InventoryCommitted;
			Subsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), CurrentSave,
				[WeakThis, UserId, TransactionId, Callback](const bool bWorldSaved)
				{
					if (UHarvestSubsystem* CurrentSubsystem = WeakThis.Get())
					{
						if (bWorldSaved)
						{
							CurrentSubsystem->FinishTransaction(UserId, TransactionId, Callback);
						}
						else
						{
							if (UHarvestSaveGame* RetrySave = CurrentSubsystem
								->GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()))
							{
								if (const FHarvestTransactionJournal* RetryJournal =
									RetrySave->PendingTransactions.Find(TransactionId))
								{
									CurrentSubsystem->ActiveResourceTransactions.Remove(
										RetryJournal->ResourceKey);
									CurrentSubsystem->ScheduleTransactionRetry(UserId, TransactionId);
								}
							}
							if (Callback) Callback(false);
						}
					}
				});
		});
}

void UHarvestSubsystem::FinishTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Inventory)
	{
		if (UHarvestSaveGame* SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()))
		{
			if (const FHarvestTransactionJournal* Journal = SaveGame->PendingTransactions.Find(TransactionId))
			{
				ActiveResourceTransactions.Remove(Journal->ResourceKey);
				ScheduleTransactionRetry(UserId, TransactionId);
			}
		}
		if (Callback) Callback(false);
		return;
	}
	const TWeakObjectPtr<UHarvestSubsystem> WeakThis(this);
	Inventory->FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, TransactionId, Callback](const bool bReceiptCleared)
		{
			UHarvestSubsystem* Subsystem = WeakThis.Get();
			UHarvestSaveGame* SaveGame = Subsystem
				? Subsystem->GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()) : nullptr;
			FHarvestTransactionJournal* PendingJournal = SaveGame
				? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
			if (!Subsystem || !SaveGame || !bReceiptCleared || !PendingJournal)
			{
				if (Subsystem && PendingJournal)
				{
					Subsystem->ActiveResourceTransactions.Remove(PendingJournal->ResourceKey);
					Subsystem->ScheduleTransactionRetry(UserId, TransactionId);
				}
				if (Callback) Callback(false);
				return;
			}
			FHarvestTransactionJournal Journal;
			if (!SaveGame->PendingTransactions.RemoveAndCopyValue(TransactionId, Journal))
			{
				if (Callback) Callback(false);
				return;
			}
			Subsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
				[WeakThis, UserId, Journal, Callback](const bool bJournalCleared)
				{
					if (UHarvestSubsystem* CurrentSubsystem = WeakThis.Get())
					{
						if (!bJournalCleared)
						{
							if (UHarvestSaveGame* CurrentSave = CurrentSubsystem
								->GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()))
							{
								CurrentSave->PendingTransactions.Add(Journal.TransactionId, Journal);
							}
							CurrentSubsystem->ScheduleTransactionRetry(UserId, Journal.TransactionId);
						}
						CurrentSubsystem->ActiveResourceTransactions.Remove(Journal.ResourceKey);
						CurrentSubsystem->bWorldDirty = !bJournalCleared;
					}
					if (Callback) Callback(bJournalCleared);
				});
		});
}

void UHarvestSubsystem::RollbackPreparedTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UHarvestSaveGame* SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
	FHarvestTransactionJournal Journal;
	if (!SaveGame || !SaveGame->PendingTransactions.RemoveAndCopyValue(TransactionId, Journal)
		|| !RobotPlayerIdentity::MatchesStoredKey(Journal.UserKey, UserId))
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->Resources.Add(Journal.ResourceKey, Journal.PreviousResourceState);
	const TWeakObjectPtr<UHarvestSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, UserId, Journal, Callback](const bool bSaved)
		{
			if (UHarvestSubsystem* Subsystem = WeakThis.Get())
			{
				if (!bSaved)
				{
					if (UHarvestSaveGame* CurrentSave =
						Subsystem->GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()))
					{
						CurrentSave->Resources.Add(Journal.ResourceKey,
							Journal.CommittedResourceState);
						CurrentSave->PendingTransactions.Add(Journal.TransactionId, Journal);
					}
					Subsystem->ScheduleTransactionRetry(UserId, Journal.TransactionId);
				}
				Subsystem->ActiveResourceTransactions.Remove(Journal.ResourceKey);
				Subsystem->bWorldDirty = !bSaved;
			}
			if (Callback) Callback(false);
		});
}

void UHarvestSubsystem::ScheduleTransactionRetry(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId)
{
	UWorld* World = GetWorld();
	if (!World || !UserId.IsValid() || TransactionId.IsEmpty())
	{
		return;
	}
	const TWeakObjectPtr<UHarvestSubsystem> WeakThis(this);
	FTimerDelegate RetryDelegate;
	RetryDelegate.BindLambda([WeakThis, UserId, TransactionId]()
	{
		UHarvestSubsystem* Subsystem = WeakThis.Get();
		UHarvestSaveGame* SaveGame = Subsystem
			? Subsystem->GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()) : nullptr;
		const FHarvestTransactionJournal* Journal = SaveGame
			? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
		if (Subsystem && Journal
			&& !Subsystem->ActiveResourceTransactions.Contains(Journal->ResourceKey))
		{
			Subsystem->ProcessTransaction(UserId, TransactionId, FRobotWriteSaveCallback());
		}
	});
	FTimerHandle RetryTimer;
	World->GetTimerManager().SetTimer(RetryTimer, RetryDelegate, 1.0f, false);
}

void UHarvestSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(HarvestSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UHarvestSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UHarvestSubsystem::OnServerQuitGame);
	Server->OnServerAutoSave.AddDynamic(this, &UHarvestSubsystem::OnServerAutoSave);
}

void UHarvestSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		TryCompletePendingLoads();
		return;
	}
	if (bWorldLoadInProgress)
	{
		return;
	}
	bWorldLoadInProgress = true;
	Server_LoadSaveGame(FUniqueNetIdRepl(), [this](const bool bSucceeded, UBaseSaveGame* LoadedSave)
	{
		bWorldLoadInProgress = false;
		bWorldSaveReady = bSucceeded && Cast<UHarvestSaveGame>(LoadedSave) != nullptr
			&& GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl()) != nullptr;
		if (!bWorldSaveReady)
		{
			const TMap<FString, FUniqueNetIdRepl> FailedPlayers = MoveTemp(PendingLoadPlayers);
			PendingLoadPlayers.Empty();
			for (const TPair<FString, FUniqueNetIdRepl>& Pair : FailedPlayers)
			{
				CompletePlayerLoad(Pair.Value, false);
			}
			return;
		}
		TryCompletePendingLoads();
	});
}

void UHarvestSubsystem::CompletePlayerLoad(const FUniqueNetIdRepl& UserId, const bool bSucceeded)
{
	UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	PendingLoadPlayers.Remove(RobotPlayerIdentity::MakeKey(UserId));
	RecoveringUsers.Remove(RobotPlayerIdentity::MakeKey(UserId));
	if (Server)
	{
		Server->CompletePlayerLoad(UserId, HarvestSaveParticipant, bSucceeded);
	}
}

void UHarvestSubsystem::TryCompletePendingLoads()
{
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!bWorldSaveReady || !Inventory)
	{
		return;
	}
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : PendingLoadPlayers)
	{
		if (!RecoveringUsers.Contains(Pair.Key) && Inventory->IsInventoryLoaded(Pair.Value))
		{
			RecoveringUsers.Add(Pair.Key);
			const FUniqueNetIdRepl UserId = Pair.Value;
			const TWeakObjectPtr<UHarvestSubsystem> WeakThis(this);
			RecoverPlayerTransactions(UserId, [WeakThis, UserId](const bool bRecovered)
			{
				if (UHarvestSubsystem* Subsystem = WeakThis.Get())
				{
					Subsystem->CompletePlayerLoad(UserId, bRecovered);
					Subsystem->TryCompletePendingLoads();
				}
			});
			break;
		}
	}
	if (PendingLoadPlayers.IsEmpty())
	{
		if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(PendingLoadTimer);
	}
	else if (UWorld* World = GetWorld(); World
		&& !World->GetTimerManager().IsTimerActive(PendingLoadTimer))
	{
		World->GetTimerManager().SetTimer(PendingLoadTimer, this,
			&UHarvestSubsystem::TryCompletePendingLoads, 0.05f, true);
	}
}

void UHarvestSubsystem::RecoverPlayerTransactions(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	const UHarvestSaveGame* SaveGame = GetSaveGame<UHarvestSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	FString TransactionId;
	for (const TPair<FString, FHarvestTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		if (Pair.Value.UserKey == UserKey && !ActiveResourceTransactions.Contains(Pair.Value.ResourceKey))
		{
			TransactionId = Pair.Key;
			break;
		}
	}
	if (TransactionId.IsEmpty())
	{
		if (Callback) Callback(true);
		return;
	}
	const TWeakObjectPtr<UHarvestSubsystem> WeakThis(this);
	ProcessTransaction(UserId, TransactionId,
		[WeakThis, UserId, Callback](const bool bSucceeded)
		{
			if (UHarvestSubsystem* Subsystem = WeakThis.Get())
			{
				if (bSucceeded)
				{
					Subsystem->RecoverPlayerTransactions(UserId, Callback);
				}
				else if (Callback)
				{
					Callback(false);
				}
			}
		});
}

void UHarvestSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!bWorldDirty)
	{
		if (Server) Server->CompletePlayerSave(UserId, HarvestSaveParticipant, true);
		return;
	}
	ServerSaveGame(FUniqueNetIdRepl(), [this, UserId](const bool bSucceeded)
	{
		if (bSucceeded && !HasUncommittedSaveData(FUniqueNetIdRepl())) bWorldDirty = false;
		if (UServerSubsystem* CurrentServer = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
		{
			CurrentServer->CompletePlayerSave(UserId, HarvestSaveParticipant, bSucceeded);
		}
	});
}

void UHarvestSubsystem::OnServerAutoSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldSaveReady || !bWorldDirty) return;
	if (!HasUncommittedSaveData(UserId)) bWorldDirty = false;
}

void UHarvestSubsystem::MarkWorldDirty()
{
	bWorldDirty = true;
	MarkSaveDataChanged(FUniqueNetIdRepl());
}

void UHarvestSubsystem::OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded)
{
	if (!UserId.IsValid() && bSucceeded && !HasUncommittedSaveData(UserId)) bWorldDirty = false;
}
