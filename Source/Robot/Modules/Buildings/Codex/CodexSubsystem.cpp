#include "CodexSubsystem.h"

#include "CodexBuilding.h"
#include "SaveGame/CodexSaveGame.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"

namespace
{
	const FName CodexSaveParticipant(TEXT("Codex"));
	constexpr int32 MaximumCodexPlayerPageSize = 64;
	constexpr int32 MaximumCodexEntryPageSize = 128;

	/** 把存档中的完整道具实例转换为不含 Map 的网络快照。 */
	FCodexItemView MakeCodexItemView(const FItemData& Entry)
	{
		FCodexItemView ItemView;
		ItemView.ItemId = Entry.ItemId;
		ItemView.Count = Entry.Count;
		ItemView.Value = Entry.Value;
		for (const TPair<FGameplayTag, float>& AttributePair : Entry.AttributeValues)
		{
			FCodexAttributeValueView& AttributeView = ItemView.AttributeValues.AddDefaulted_GetRef();
			AttributeView.Attribute = AttributePair.Key;
			AttributeView.Value = AttributePair.Value;
		}
		ItemView.AttributeValues.Sort([](const FCodexAttributeValueView& Left, const FCodexAttributeValueView& Right)
		{
			return Left.Attribute.ToString() < Right.Attribute.ToString();
		});
		return ItemView;
	}
}

void UCodexSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UCodexSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerPlayerReady.RemoveAll(this);
	}
	ActiveUsers.Reset();
	PendingLoadPlayers.Reset();
	bWorldLoadInProgress = false;
	bPlayerRegistrationInProgress = false;
	bWorldSaveReady = false;
	Super::Deinitialize();
}

FString UCodexSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	const UWorldContextSubsystem* WorldContext = GetGameInstance() ? GetGameInstance()->GetSubsystem<UWorldContextSubsystem>() : nullptr;
	const FString Namespace = WorldContext ? WorldContext->GetWorldSaveNamespace() : FString();
	return Namespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *Namespace);
}

ERobotSaveScope UCodexSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return ERobotSaveScope::World;
}

FString UCodexSubsystem::GetSlotName() const
{
	return TEXT("World.Codex");
}

TSubclassOf<UBaseSaveGame> UCodexSubsystem::GetSaveGameClass()
{
	return UCodexSaveGame::StaticClass();
}

UCodexSaveGame* UCodexSubsystem::GetWorldCodexSave() const
{
	return const_cast<UCodexSubsystem*>(this)->GetSaveGame<UCodexSaveGame>(FUniqueNetIdRepl());
}

FCodexWorldPlayerData* UCodexSubsystem::FindPlayerData(const FString& UserKey) const
{
	UCodexSaveGame* SaveGame = GetWorldCodexSave();
	return SaveGame && !UserKey.IsEmpty() ? SaveGame->Players.Find(UserKey) : nullptr;
}

FCodexWorldPlayerData* UCodexSubsystem::EnsurePlayerData(const FUniqueNetIdRepl& UserId, bool& bOutChanged)
{
	bOutChanged = false;
	UCodexSaveGame* SaveGame = GetWorldCodexSave();
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (!SaveGame || !UserId.IsValid() || UserKey.IsEmpty()) return nullptr;
	FCodexWorldPlayerData* PlayerData = SaveGame->Players.Find(UserKey);
	if (!PlayerData)
	{
		FCodexWorldPlayerData NewPlayerData;
		NewPlayerData.UserKey = UserKey;
		PlayerData = &SaveGame->Players.Add(UserKey, MoveTemp(NewPlayerData));
		bOutChanged = true;
	}
	FString LatestPlayerName;
	const AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	if (GameState)
	{
		for (const APlayerState* Candidate : GameState->PlayerArray)
		{
			if (Candidate && RobotPlayerIdentity::Matches(Candidate->GetUniqueId(), UserId))
			{
				LatestPlayerName = Candidate->GetPlayerName().TrimStartAndEnd().Left(256);
				break;
			}
		}
	}
	if (LatestPlayerName.IsEmpty())
	{
		LatestPlayerName = PlayerData->PlayerName.IsEmpty() ? UserKey : PlayerData->PlayerName;
	}
	if (PlayerData->UserKey != UserKey || PlayerData->PlayerName != LatestPlayerName)
	{
		PlayerData->UserKey = UserKey;
		PlayerData->PlayerName = LatestPlayerName;
		bOutChanged = true;
	}
	return PlayerData;
}

void UCodexSubsystem::Server_SubmitItem(ARobotPlayerState* PlayerState, UCodexBuildingComponent* Workbench, const int32 InventorySlot, const FCodexOperationCallback& Callback)
{
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	bool bPlayerDataChanged = false;
	FCodexWorldPlayerData* PlayerData = EnsurePlayerData(UserId, bPlayerDataChanged);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	TArray<FItemData> Items;
	if (Inventory) Inventory->Server_GetItems(Items);
	const FItemData* Source = Items.FindByPredicate([InventorySlot](const FItemData& Item) { return Item.Slot == InventorySlot; });
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->CanPerformGameplayActions()
		|| !bWorldSaveReady || !UserId.IsValid() || !Workbench
		|| !Workbench->Server_IsWithinAccessRange(PlayerState->GetPawn()) || !PlayerData
		|| !InventorySubsystem || !Source || Source->Count <= 0
		|| !Workbench->IsItemAllowed(Source->ItemId) || PlayerData->Entries.Contains(Source->ItemId)
		|| ActiveUsers.Contains(UserKey))
	{
		if (Callback) Callback(false, Source ? Source->ItemId : FString());
		return;
	}
	FItemData Entry = *Source;
	Entry.Slot = 0;
	Entry.Count = 1;
	BeginCodexTransaction(UserId, UserKey, Entry, InventorySlot, false, Items, Callback);
}

void UCodexSubsystem::Server_RemoveItem(ARobotPlayerState* PlayerState, UCodexBuildingComponent* Workbench, const FString& ItemId, const int32 InventorySlot, const FCodexOperationCallback& Callback)
{
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	bool bPlayerDataChanged = false;
	FCodexWorldPlayerData* PlayerData = EnsurePlayerData(UserId, bPlayerDataChanged);
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	TArray<FItemData> OriginalItems;
	if (Inventory) Inventory->Server_GetItems(OriginalItems);
	const FItemData* SavedEntry = PlayerData ? PlayerData->Entries.Find(ItemId) : nullptr;
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->CanPerformGameplayActions()
		|| !bWorldSaveReady || !UserId.IsValid() || !Workbench
		|| !Workbench->Server_IsWithinAccessRange(PlayerState->GetPawn()) || !InventorySubsystem
		|| !Inventory || InventorySlot < 0 || !SavedEntry || ActiveUsers.Contains(UserKey))
	{
		if (Callback) Callback(false, ItemId);
		return;
	}
	BeginCodexTransaction(UserId, UserKey, *SavedEntry, InventorySlot, true, OriginalItems, Callback);
}

void UCodexSubsystem::BeginCodexTransaction(const FUniqueNetIdRepl& UserId, const FString& UserKey, const FItemData& Entry, const int32 InventorySlot, const bool bRemove, const TArray<FItemData>& OriginalItems, const FCodexOperationCallback& Callback)
{
	UCodexSaveGame* SaveGame = GetWorldCodexSave();
	FCodexWorldPlayerData* PlayerData = FindPlayerData(UserKey);
	if (!SaveGame || !PlayerData)
	{
		if (Callback) Callback(false, Entry.ItemId);
		return;
	}
	FCodexTransactionJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.UserId = UserId;
	Journal.UserKey = UserKey;
	Journal.Entry = Entry;
	Journal.InventorySlot = InventorySlot;
	Journal.bRemove = bRemove;
	PlayerData->PendingTransactions.Add(Journal.TransactionId, Journal);
	ActiveUsers.Add(UserKey);
	const TWeakObjectPtr<UCodexSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, UserId, UserKey, Journal, OriginalItems, Callback](const bool bPrepared)
	{
		UCodexSubsystem* Subsystem = WeakThis.Get();
		FCodexWorldPlayerData* CurrentPlayerData = Subsystem ? Subsystem->FindPlayerData(UserKey) : nullptr;
		UInventorySubsystem* Inventory = Subsystem && Subsystem->GetGameInstance() ? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
		if (!Subsystem || !CurrentPlayerData || !Inventory || !bPrepared)
		{
			if (CurrentPlayerData) CurrentPlayerData->PendingTransactions.Remove(Journal.TransactionId);
			if (Subsystem) Subsystem->ActiveUsers.Remove(UserKey);
			if (Callback) Callback(false, Journal.Entry.ItemId);
			return;
		}
		FItemData Change = Journal.Entry;
		Change.Slot = Journal.InventorySlot;
		Change.Count = Journal.bRemove ? 1 : -1;
		Inventory->ApplyInventoryTransaction(UserId, Journal.TransactionId, Journal.InventorySlot, Change,
			[WeakThis, UserId, UserKey, Journal, OriginalItems, Callback](const bool bInventorySaved)
		{
			UCodexSubsystem* CurrentSubsystem = WeakThis.Get();
			UCodexSaveGame* TransactionSave = CurrentSubsystem ? CurrentSubsystem->GetWorldCodexSave() : nullptr;
			FCodexWorldPlayerData* TransactionPlayerData = CurrentSubsystem ? CurrentSubsystem->FindPlayerData(UserKey) : nullptr;
			if (!CurrentSubsystem || !TransactionSave || !TransactionPlayerData)
			{
				if (CurrentSubsystem) CurrentSubsystem->ActiveUsers.Remove(UserKey);
				if (Callback) Callback(false, Journal.Entry.ItemId);
				return;
			}
			if (!bInventorySaved)
			{
				TransactionPlayerData->PendingTransactions.Remove(Journal.TransactionId);
				CurrentSubsystem->ActiveUsers.Remove(UserKey);
				CurrentSubsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), TransactionSave, FRobotWriteSaveCallback());
				if (Callback) Callback(false, Journal.Entry.ItemId);
				return;
			}
			if (Journal.bRemove) TransactionPlayerData->Entries.Remove(Journal.Entry.ItemId);
			else TransactionPlayerData->Entries.Add(Journal.Entry.ItemId, Journal.Entry);
			TransactionPlayerData->PendingTransactions.Remove(Journal.TransactionId);
			CurrentSubsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), TransactionSave,
				[WeakThis, UserId, UserKey, Journal, OriginalItems, Callback](const bool bSaved)
			{
				UCodexSubsystem* FinalSubsystem = WeakThis.Get();
				if (!FinalSubsystem) return;
				UInventorySubsystem* FinalInventory = FinalSubsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
				if (bSaved)
				{
					FinalSubsystem->ActiveUsers.Remove(UserKey);
					if (FinalInventory) FinalInventory->FinalizeInventoryTransaction(UserId, Journal.TransactionId);
					if (Callback) Callback(true, Journal.Entry.ItemId);
					return;
				}
				if (FCodexWorldPlayerData* FailedPlayerData = FinalSubsystem->FindPlayerData(UserKey))
				{
					if (Journal.bRemove) FailedPlayerData->Entries.Add(Journal.Entry.ItemId, Journal.Entry);
					else FailedPlayerData->Entries.Remove(Journal.Entry.ItemId);
					FailedPlayerData->PendingTransactions.Add(Journal.TransactionId, Journal);
				}
				if (FinalInventory)
				{
					FinalInventory->RollbackInventoryBatchTransaction(UserId, Journal.TransactionId,
						OriginalItems, [WeakThis, UserKey, Journal, Callback](const bool bRolledBack)
					{
						if (UCodexSubsystem* RollbackSubsystem = WeakThis.Get())
						{
							if (bRolledBack)
							{
								if (FCodexWorldPlayerData* RollbackPlayerData = RollbackSubsystem->FindPlayerData(UserKey))
								{
									RollbackPlayerData->PendingTransactions.Remove(Journal.TransactionId);
									RollbackSubsystem->Server_SaveSaveGame(FUniqueNetIdRepl(),
										RollbackSubsystem->GetWorldCodexSave(), FRobotWriteSaveCallback());
								}
							}
							RollbackSubsystem->ActiveUsers.Remove(UserKey);
						}
						if (Callback) Callback(false, Journal.Entry.ItemId);
					});
					return;
				}
				FinalSubsystem->ActiveUsers.Remove(UserKey);
				if (Callback) Callback(false, Journal.Entry.ItemId);
			});
		}, !Journal.bRemove);
	});
}

void UCodexSubsystem::RecoverPendingTransactions(const FUniqueNetIdRepl& UserId)
{
	RecoverNextTransaction(UserId);
}

void UCodexSubsystem::RecoverNextTransaction(const FUniqueNetIdRepl& UserId)
{
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	UCodexSaveGame* SaveGame = GetWorldCodexSave();
	FCodexWorldPlayerData* PlayerData = FindPlayerData(UserKey);
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!bWorldSaveReady || !SaveGame || !PlayerData || !Inventory
		|| !Inventory->IsInventoryLoaded(UserId) || ActiveUsers.Contains(UserKey)) return;
	FCodexTransactionJournal Journal;
	bool bHasPending = false;
	for (const TPair<FString, FCodexTransactionJournal>& Pair : PlayerData->PendingTransactions)
	{
		Journal = Pair.Value;
		bHasPending = true;
		break;
	}
	if (!bHasPending) return;
	ActiveUsers.Add(UserKey);
	const bool bInventoryCommitted = Inventory->HasAppliedInventoryTransaction(UserId, Journal.TransactionId);
	if (bInventoryCommitted)
	{
		if (Journal.bRemove) PlayerData->Entries.Remove(Journal.Entry.ItemId);
		else PlayerData->Entries.Add(Journal.Entry.ItemId, Journal.Entry);
	}
	PlayerData->PendingTransactions.Remove(Journal.TransactionId);
	const TWeakObjectPtr<UCodexSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, UserId, UserKey, Journal, bInventoryCommitted](const bool bSaved)
	{
		UCodexSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		Subsystem->ActiveUsers.Remove(UserKey);
		if (!bSaved)
		{
			if (FCodexWorldPlayerData* FailedPlayerData = Subsystem->FindPlayerData(UserKey))
			{
				if (bInventoryCommitted)
				{
					if (Journal.bRemove) FailedPlayerData->Entries.Add(Journal.Entry.ItemId, Journal.Entry);
					else FailedPlayerData->Entries.Remove(Journal.Entry.ItemId);
				}
				FailedPlayerData->PendingTransactions.Add(Journal.TransactionId, Journal);
			}
			return;
		}
		if (bInventoryCommitted)
		{
			if (UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
			{
				CurrentInventory->FinalizeInventoryTransaction(UserId, Journal.TransactionId);
			}
		}
		Subsystem->RecoverNextTransaction(UserId);
	});
}

bool UCodexSubsystem::GetWorldPlayerPage(const int32 Offset, const int32 Limit, FCodexPlayerPage& OutPage) const
{
	OutPage = FCodexPlayerPage();
	const UCodexSaveGame* SaveGame = GetWorldCodexSave();
	if (!bWorldSaveReady || !SaveGame || Offset < 0 || Limit <= 0 || Limit > MaximumCodexPlayerPageSize) return false;
	TArray<FCodexPlayerSummary> Players;
	Players.Reserve(SaveGame->Players.Num());
	for (const TPair<FString, FCodexWorldPlayerData>& Pair : SaveGame->Players)
	{
		FCodexPlayerSummary& Summary = Players.AddDefaulted_GetRef();
		Summary.UserKey = Pair.Key;
		Summary.PlayerName = Pair.Value.PlayerName;
		Summary.EntryCount = Pair.Value.Entries.Num();
	}
	Players.Sort([](const FCodexPlayerSummary& Left, const FCodexPlayerSummary& Right)
	{
		const int32 NameComparison = Left.PlayerName.Compare(Right.PlayerName, ESearchCase::IgnoreCase);
		return NameComparison == 0 ? Left.UserKey < Right.UserKey : NameComparison < 0;
	});
	const int32 StartIndex = FMath::Min(Offset, Players.Num());
	const int32 EndIndex = FMath::Min(StartIndex + Limit, Players.Num());
	for (int32 Index = StartIndex; Index < EndIndex; ++Index) OutPage.Players.Add(Players[Index]);
	OutPage.NextOffset = EndIndex;
	OutPage.bHasMore = EndIndex < Players.Num();
	return true;
}

bool UCodexSubsystem::GetPlayerEntryPage(const FString& TargetUserKey, const int32 Offset, const int32 Limit, FCodexEntryPage& OutPage) const
{
	OutPage = FCodexEntryPage();
	const FCodexWorldPlayerData* PlayerData = FindPlayerData(TargetUserKey);
	if (!bWorldSaveReady || !PlayerData || TargetUserKey.IsEmpty() || Offset < 0
		|| Limit <= 0 || Limit > MaximumCodexEntryPageSize) return false;
	TArray<const FItemData*> Entries;
	Entries.Reserve(PlayerData->Entries.Num());
	for (const TPair<FString, FItemData>& Pair : PlayerData->Entries) Entries.Add(&Pair.Value);
	Entries.Sort([](const FItemData& Left, const FItemData& Right)
	{
		return Left.ItemId < Right.ItemId;
	});
	const int32 StartIndex = FMath::Min(Offset, Entries.Num());
	const int32 EndIndex = FMath::Min(StartIndex + Limit, Entries.Num());
	OutPage.bSucceeded = true;
	OutPage.UserKey = TargetUserKey;
	OutPage.PlayerName = PlayerData->PlayerName;
	for (int32 Index = StartIndex; Index < EndIndex; ++Index)
	{
		OutPage.Entries.Add(MakeCodexItemView(*Entries[Index]));
	}
	OutPage.NextOffset = EndIndex;
	OutPage.bHasMore = EndIndex < Entries.Num();
	return true;
}

void UCodexSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(CodexSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UCodexSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UCodexSubsystem::OnServerQuitGame);
	Server->OnServerPlayerReady.AddDynamic(this, &UCodexSubsystem::OnServerPlayerReady);
}

void UCodexSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid()) return;
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		ProcessPendingLoads();
		return;
	}
	if (bWorldLoadInProgress) return;
	bWorldLoadInProgress = true;
	const FUniqueNetIdRepl WorldSaveId;
	Server_LoadSaveGame(WorldSaveId, [this, WorldSaveId](const bool bLoaded,
		const bool bSaveNotFound, UBaseSaveGame* SaveObject)
	{
		bWorldLoadInProgress = false;
		if (!bLoaded)
		{
			EnsureSaveGameAfterLoad(WorldSaveId, bLoaded, bSaveNotFound);
		}
		else if (!Cast<UCodexSaveGame>(SaveObject) && !GetSaveGame<UCodexSaveGame>(WorldSaveId))
		{
			InitSaveGame(WorldSaveId);
		}
		bWorldSaveReady = GetSaveGame<UCodexSaveGame>(WorldSaveId) != nullptr;
		if (!bWorldSaveReady)
		{
			const TMap<FString, FUniqueNetIdRepl> FailedPlayers = PendingLoadPlayers;
			PendingLoadPlayers.Reset();
			CompleteLoadBatch(FailedPlayers, false);
			return;
		}
		ProcessPendingLoads();
	});
}

void UCodexSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldSaveId;
	ServerSaveGame(WorldSaveId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, CodexSaveParticipant, bSucceeded);
		}
	});
}

void UCodexSubsystem::ProcessPendingLoads()
{
	if (!bWorldSaveReady || bWorldLoadInProgress || bPlayerRegistrationInProgress
		|| PendingLoadPlayers.IsEmpty()) return;
	const TMap<FString, FUniqueNetIdRepl> Players = PendingLoadPlayers;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		PendingLoadPlayers.Remove(Pair.Key);
	}
	bool bChanged = false;
	bool bSucceeded = true;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		bool bPlayerChanged = false;
		bSucceeded = EnsurePlayerData(Pair.Value, bPlayerChanged) != nullptr;
		bChanged |= bPlayerChanged;
		if (!bSucceeded) break;
	}
	if (!bSucceeded || !bChanged)
	{
		CompleteLoadBatch(Players, bSucceeded);
		ProcessPendingLoads();
		return;
	}
	bPlayerRegistrationInProgress = true;
	const TWeakObjectPtr<UCodexSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), GetWorldCodexSave(), [WeakThis, Players](const bool bSaved)
	{
		if (UCodexSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->bPlayerRegistrationInProgress = false;
			Subsystem->CompleteLoadBatch(Players, bSaved);
			Subsystem->ProcessPendingLoads();
		}
	});
}

void UCodexSubsystem::CompleteLoadBatch(const TMap<FString, FUniqueNetIdRepl>& Players, const bool bSucceeded) const
{
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	if (!Server) return;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		Server->CompletePlayerLoad(Pair.Value, CodexSaveParticipant, bSucceeded);
	}
}

void UCodexSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (!bLoadSucceeded) return;
	bool bChanged = false;
	EnsurePlayerData(UserId, bChanged);
	if (bChanged)
	{
		Server_SaveSaveGame(FUniqueNetIdRepl(), GetWorldCodexSave(), FRobotWriteSaveCallback());
	}
	RecoverPendingTransactions(UserId);
}
