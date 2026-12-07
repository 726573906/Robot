#include "CoreBlueprintSubsystem.h"

#include "CoreCraftingBuilding.h"
#include "SaveGame/CoreBlueprintSaveGame.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"

namespace
{
	const FName CoreBlueprintSaveParticipant(TEXT("CoreBlueprint"));
}

void UCoreBlueprintSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UCoreBlueprintSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerPlayerReady.RemoveAll(this);
	}
	ActiveLearners.Reset();
	Super::Deinitialize();
}

FString UCoreBlueprintSubsystem::GetSlotName() const
{
	return TEXT("Player.CoreBlueprints");
}

TSubclassOf<UBaseSaveGame> UCoreBlueprintSubsystem::GetSaveGameClass()
{
	return UCoreBlueprintSaveGame::StaticClass();
}

bool UCoreBlueprintSubsystem::IsBlueprintUnlocked(const FUniqueNetIdRepl& UserId,
	const FString& BlueprintItemId) const
{
	const UCoreBlueprintSaveGame* SaveGame = const_cast<UCoreBlueprintSubsystem*>(this)
		->GetSaveGame<UCoreBlueprintSaveGame>(UserId);
	return SaveGame && !BlueprintItemId.IsEmpty()
		&& SaveGame->UnlockedBlueprintItemIds.Contains(BlueprintItemId);
}

void UCoreBlueprintSubsystem::GetUnlockedBlueprints(const FUniqueNetIdRepl& UserId,
	TArray<FString>& OutBlueprintItemIds) const
{
	OutBlueprintItemIds.Reset();
	const UCoreBlueprintSaveGame* SaveGame = const_cast<UCoreBlueprintSubsystem*>(this)
		->GetSaveGame<UCoreBlueprintSaveGame>(UserId);
	if (SaveGame)
	{
		for (const FString& BlueprintItemId : SaveGame->UnlockedBlueprintItemIds)
		{
			OutBlueprintItemIds.Add(BlueprintItemId);
		}
		OutBlueprintItemIds.Sort();
	}
}

void UCoreBlueprintSubsystem::Server_LearnBlueprint(ARobotPlayerState* PlayerState,
	UCoreCraftingComponent* Workbench, const int32 InventorySlot,
	const FCoreBlueprintLearnCallback& Callback)
{
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	UCoreBlueprintSaveGame* SaveGame = GetSaveGame<UCoreBlueprintSaveGame>(UserId);
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	TArray<FItemData> Items;
	if (Inventory)
	{
		Inventory->Server_GetItems(Items);
	}
	const FItemData* Source = Items.FindByPredicate([InventorySlot](const FItemData& Item)
	{
		return Item.Slot == InventorySlot;
	});
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->CanPerformGameplayActions()
		|| !UserId.IsValid() || !Workbench || !Workbench->Server_IsWithinAccessRange(PlayerState->GetPawn())
		|| !SaveGame || !InventorySubsystem || !Source || Source->Count <= 0
		|| !Workbench->IsBlueprintItemConfigured(Source->ItemId)
		|| SaveGame->UnlockedBlueprintItemIds.Contains(Source->ItemId)
		|| ActiveLearners.Contains(UserKey))
	{
		if (Callback) Callback(false, Source ? Source->ItemId : FString());
		return;
	}

	const FString BlueprintItemId = Source->ItemId;
	const int32 BlueprintValue = Source->Value;
	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	FCoreBlueprintTransactionJournal Journal;
	Journal.TransactionId = TransactionId;
	Journal.BlueprintItemId = BlueprintItemId;
	Journal.InventorySlot = InventorySlot;
	Journal.ItemValue = BlueprintValue;
	SaveGame->PendingTransactions.Add(TransactionId, Journal);
	ActiveLearners.Add(UserKey);
	const TWeakObjectPtr<UCoreBlueprintSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, UserKey, TransactionId, InventorySlot, BlueprintItemId, BlueprintValue,
			Callback](const bool bPrepared)
	{
		UCoreBlueprintSubsystem* Subsystem = WeakThis.Get();
		UCoreBlueprintSaveGame* CurrentSave = Subsystem
			? Subsystem->GetSaveGame<UCoreBlueprintSaveGame>(UserId) : nullptr;
		UInventorySubsystem* CurrentInventory = Subsystem && Subsystem->GetGameInstance()
			? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
		if (!Subsystem || !bPrepared || !CurrentSave || !CurrentInventory)
		{
			if (CurrentSave) CurrentSave->PendingTransactions.Remove(TransactionId);
			if (Subsystem) Subsystem->ActiveLearners.Remove(UserKey);
			if (Callback) Callback(false, BlueprintItemId);
			return;
		}
		CurrentInventory->ApplyInventoryTransaction(UserId, TransactionId, InventorySlot,
			BlueprintItemId, -1, BlueprintValue,
			[WeakThis, UserId, UserKey, TransactionId, InventorySlot, BlueprintItemId, BlueprintValue,
				Callback](const bool bInventorySaved)
		{
			UCoreBlueprintSubsystem* CurrentSubsystem = WeakThis.Get();
			UCoreBlueprintSaveGame* TransactionSave = CurrentSubsystem
				? CurrentSubsystem->GetSaveGame<UCoreBlueprintSaveGame>(UserId) : nullptr;
			if (!CurrentSubsystem || !TransactionSave)
			{
				if (CurrentSubsystem)
				{
					CurrentSubsystem->ActiveLearners.Remove(UserKey);
				}
				if (Callback) Callback(false, BlueprintItemId);
				return;
			}
			if (!bInventorySaved)
			{
				TransactionSave->PendingTransactions.Remove(TransactionId);
				CurrentSubsystem->ActiveLearners.Remove(UserKey);
				CurrentSubsystem->Server_SaveSaveGame(UserId, TransactionSave, FRobotWriteSaveCallback());
				if (Callback) Callback(false, BlueprintItemId);
				return;
			}
			TransactionSave->UnlockedBlueprintItemIds.Add(BlueprintItemId);
			TransactionSave->PendingTransactions.Remove(TransactionId);
			CurrentSubsystem->Server_SaveSaveGame(UserId, TransactionSave,
				[WeakThis, UserId, UserKey, TransactionId, InventorySlot, BlueprintItemId,
					BlueprintValue, Callback](const bool bBlueprintSaved)
			{
				UCoreBlueprintSubsystem* FinalSubsystem = WeakThis.Get();
				if (!FinalSubsystem) return;
				UInventorySubsystem* FinalInventory = FinalSubsystem->GetGameInstance()
					->GetSubsystem<UInventorySubsystem>();
				if (bBlueprintSaved)
				{
					FinalSubsystem->ActiveLearners.Remove(UserKey);
					if (FinalInventory) FinalInventory->FinalizeInventoryTransaction(UserId, TransactionId);
					if (Callback) Callback(true, BlueprintItemId);
					return;
				}
				if (UCoreBlueprintSaveGame* FailedSave =
					FinalSubsystem->GetSaveGame<UCoreBlueprintSaveGame>(UserId))
				{
					FailedSave->UnlockedBlueprintItemIds.Remove(BlueprintItemId);
					FCoreBlueprintTransactionJournal RetryJournal;
					RetryJournal.TransactionId = TransactionId;
					RetryJournal.BlueprintItemId = BlueprintItemId;
					RetryJournal.InventorySlot = InventorySlot;
					RetryJournal.ItemValue = BlueprintValue;
					FailedSave->PendingTransactions.Add(TransactionId, RetryJournal);
				}
				if (FinalInventory)
				{
					FinalInventory->RollbackInventoryTransaction(UserId, TransactionId, InventorySlot,
						BlueprintItemId, -1, BlueprintValue,
						[WeakThis, UserId, UserKey, TransactionId, BlueprintItemId,
							Callback](const bool bRolledBack)
					{
						if (UCoreBlueprintSubsystem* RollbackSubsystem = WeakThis.Get())
						{
							if (bRolledBack)
							{
								if (UCoreBlueprintSaveGame* RollbackSave = RollbackSubsystem
									->GetSaveGame<UCoreBlueprintSaveGame>(UserId))
								{
									RollbackSave->PendingTransactions.Remove(TransactionId);
									RollbackSubsystem->Server_SaveSaveGame(UserId, RollbackSave,
										FRobotWriteSaveCallback());
								}
							}
							RollbackSubsystem->ActiveLearners.Remove(UserKey);
						}
						if (Callback) Callback(false, BlueprintItemId);
					});
					return;
				}
				FinalSubsystem->ActiveLearners.Remove(UserKey);
				if (Callback) Callback(false, BlueprintItemId);
			});
		}, true);
	});
}

void UCoreBlueprintSubsystem::RecoverPendingTransactions(const FUniqueNetIdRepl& UserId)
{
	RecoverNextTransaction(UserId);
}

void UCoreBlueprintSubsystem::RecoverNextTransaction(const FUniqueNetIdRepl& UserId)
{
	UCoreBlueprintSaveGame* SaveGame = GetSaveGame<UCoreBlueprintSaveGame>(UserId);
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!SaveGame || !Inventory || !Inventory->IsInventoryLoaded(UserId)) return;
	FCoreBlueprintTransactionJournal Journal;
	bool bHasPending = false;
	for (const TPair<FString, FCoreBlueprintTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		Journal = Pair.Value;
		bHasPending = true;
		break;
	}
	if (!bHasPending) return;
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (ActiveLearners.Contains(UserKey)) return;
	ActiveLearners.Add(UserKey);
	const bool bInventoryCommitted = Inventory->HasAppliedInventoryTransaction(UserId, Journal.TransactionId);
	if (bInventoryCommitted)
	{
		SaveGame->UnlockedBlueprintItemIds.Add(Journal.BlueprintItemId);
	}
	SaveGame->PendingTransactions.Remove(Journal.TransactionId);
	const TWeakObjectPtr<UCoreBlueprintSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, UserKey, Journal, bInventoryCommitted](const bool bSaved)
	{
		UCoreBlueprintSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		Subsystem->ActiveLearners.Remove(UserKey);
		if (!bSaved)
		{
			if (UCoreBlueprintSaveGame* FailedSave = Subsystem->GetSaveGame<UCoreBlueprintSaveGame>(UserId))
			{
				if (bInventoryCommitted) FailedSave->UnlockedBlueprintItemIds.Remove(Journal.BlueprintItemId);
				FailedSave->PendingTransactions.Add(Journal.TransactionId, Journal);
			}
			return;
		}
		if (bInventoryCommitted)
		{
			if (UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
			{
				Inventory->FinalizeInventoryTransaction(UserId, Journal.TransactionId);
			}
		}
		Subsystem->RecoverNextTransaction(UserId);
	});
}

void UCoreBlueprintSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(CoreBlueprintSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UCoreBlueprintSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UCoreBlueprintSubsystem::OnServerQuitGame);
	Server->OnServerPlayerReady.AddDynamic(this, &UCoreBlueprintSubsystem::OnServerPlayerReady);
}

void UCoreBlueprintSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded, UBaseSaveGame* SaveObject)
	{
		if (!bSucceeded || !Cast<UCoreBlueprintSaveGame>(SaveObject))
		{
			InitSaveGame(UserId);
		}
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerLoad(UserId, CoreBlueprintSaveParticipant,
				GetSaveGame<UCoreBlueprintSaveGame>(UserId) != nullptr);
		}
	});
}

void UCoreBlueprintSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	ServerSaveGame(UserId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, CoreBlueprintSaveParticipant, bSucceeded);
		}
	});
}

void UCoreBlueprintSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId,
	const bool bLoadSucceeded)
{
	if (bLoadSucceeded) RecoverPendingTransactions(UserId);
}
