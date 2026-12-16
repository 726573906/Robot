#include "PlantingSubsystem.h"
#include "PlantingBuilding.h"
#include "Cfgs/PlantingConfig.h"
#include "SaveGame/PlantingSaveGame.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/Data/ItemType.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/WeatherTime/TimeSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "TimerManager.h"

namespace
{
	const FName Participant(TEXT("Planting"));
	/** 单笔种植事务等待存档收敛的最大重试次数；超过后清理日志并释放建筑锁。 */
	constexpr int32 MaxPlantingTransactionRetries = 60;
	FString BuildingId(const UActorComponent* C) { const ABaseBuilding* B=C?Cast<ABaseBuilding>(C->GetOwner()):nullptr; return B?B->GetUniqueId():FString(); }
	const FItemData* SlotItem(const UInventoryComponent* I,int32 Slot) { return I?I->ItemDatas.ItemDatas.FindByPredicate([Slot](const FItemData& X){return X.Slot==Slot&&X.Count>0;}):nullptr; }
	float ParsePercent(const FString& Value) { return FMath::Clamp(Value.IsEmpty()?0.0f:FCString::Atof(*Value),0.0f,100.0f); }
	int64 ParseSeconds(const FString& Value) { return FMath::Max<int64>(0,Value.IsEmpty()?0:FCString::Atoi64(*Value)); }
}

void UPlantingSubsystem::Initialize(FSubsystemCollectionBase& C){Super::Initialize(C);BindServer(C);}
void UPlantingSubsystem::Deinitialize(){if(UServerSubsystem* S=GetGameInstance()->GetSubsystem<UServerSubsystem>()){S->OnServerStartGame.RemoveAll(this);S->OnServerQuitGame.RemoveAll(this);S->OnServerPlayerReady.RemoveAll(this);} Planters.Reset();Hybridizers.Reset();ActiveBuildingOperations.Reset();TransactionRetryCounts.Reset();PendingPlanters.Reset();PendingHybridizers.Reset();Super::Deinitialize();}
void UPlantingSubsystem::BindServer(FSubsystemCollectionBase& C){UServerSubsystem* S=C.InitializeDependency<UServerSubsystem>();S->RegisterSaveParticipant(Participant);S->OnServerStartGame.AddDynamic(this,&ThisClass::OnServerStartGame);S->OnServerQuitGame.AddDynamic(this,&ThisClass::OnServerQuitGame);S->OnServerPlayerReady.AddDynamic(this,&ThisClass::OnServerPlayerReady);}
FString UPlantingSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& U) const {if(U.IsValid())return Super::GetSaveOwnerKey(U);const UWorldContextSubsystem* W=GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();const FString N=W?W->GetWorldSaveNamespace():FString();return N.IsEmpty()?FString():FString::Printf(TEXT("World_%s"),*N);}
ERobotSaveScope UPlantingSubsystem::GetSaveScope(const FUniqueNetIdRepl& U) const{return U.IsValid()?ERobotSaveScope::Player:ERobotSaveScope::World;}
TSubclassOf<UBaseSaveGame> UPlantingSubsystem::GetSaveGameClass(){return UPlantingSaveGame::StaticClass();}
void UPlantingSubsystem::OnServerStartGame(const FUniqueNetIdRepl& U)
{
	if (!U.IsValid()) return;
	PendingPlayers.Add(RobotPlayerIdentity::MakeKey(U), U);
	if (bReady)
	{
		if (UServerSubsystem* S = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			S->CompletePlayerLoad(U, Participant, true);
		PendingPlayers.Remove(RobotPlayerIdentity::MakeKey(U));
		return;
	}
	if (bLoading) return;
	bLoading = true;
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	Server_LoadSaveGame(FUniqueNetIdRepl(), [WeakThis](bool Ok, UBaseSaveGame* O)
	{
		UPlantingSubsystem* Self = WeakThis.Get();
		if (!Self) return;
		Self->bLoading = false;
		if ((!Ok || !Cast<UPlantingSaveGame>(O))
			&& !Self->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))
		{
			Self->InitSaveGame(FUniqueNetIdRepl());
		}
		Self->bReady = Self->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()) != nullptr;
		const TArray<TWeakObjectPtr<UPlantingBuildingComponent>> PP = Self->PendingPlanters;
		const TArray<TWeakObjectPtr<USeedHybridBuildingComponent>> PH = Self->PendingHybridizers;
		Self->PendingPlanters.Reset();
		Self->PendingHybridizers.Reset();
		for (const TWeakObjectPtr<UPlantingBuildingComponent>& C : PP)
			if (C.IsValid()) Self->RegisterPlanter(C.Get());
		for (const TWeakObjectPtr<USeedHybridBuildingComponent>& C : PH)
			if (C.IsValid()) Self->RegisterHybridizer(C.Get());
		if (UServerSubsystem* S = Self->GetGameInstance()->GetSubsystem<UServerSubsystem>())
			for (const TPair<FString, FUniqueNetIdRepl>& P : Self->PendingPlayers)
				S->CompletePlayerLoad(P.Value, Participant, Self->bReady);
		Self->PendingPlayers.Reset();
	});
}
void UPlantingSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& U,const bool bLoadSucceeded){if(bLoadSucceeded&&bReady)RecoverPlayerTransactions(U);}
void UPlantingSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& U)
{
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	ServerSaveGame(FUniqueNetIdRepl(), [WeakThis, U](bool Ok)
	{
		if (UPlantingSubsystem* Self = WeakThis.Get())
		{
			if (UServerSubsystem* S = Self->GetGameInstance()->GetSubsystem<UServerSubsystem>())
				S->CompletePlayerSave(U, Participant, Ok);
		}
	});
}
UPlantingConfigDataAsset* UPlantingSubsystem::GetConfig() const {UPlantingConfigDataAsset* A=nullptr;if(UDataAssetSubsystem* D=GetGameInstance()->GetSubsystem<UDataAssetSubsystem>())D->GetConfigDataAsset(UPlantingConfigDataAsset::GetPlantingConfigDataAssetName(),A);return A;}
int64 UPlantingSubsystem::GetNow() const {const UBuildingManagerSubsystem* B=GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>();return B?B->GetNow():FDateTime::UtcNow().ToUnixTimestamp();}
void UPlantingSubsystem::SaveWorld(const FRobotWriteSaveCallback& C){Server_SaveSaveGame(FUniqueNetIdRepl(),GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()),C);}
void UPlantingSubsystem::RegisterPlanter(UPlantingBuildingComponent* C){const FString I=BuildingId(C);if(!C||I.IsEmpty()||!bReady){if(C)PendingPlanters.AddUnique(C);return;}Planters.Add(I,C);UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());FPlantingBuildingState St=S&&S->Planters.Contains(I)?S->Planters[I]:FPlantingBuildingState();St.BuildingUniqueId=I;C->Server_ApplyState(St);}
void UPlantingSubsystem::UnregisterPlanter(UPlantingBuildingComponent* C){const FString I=BuildingId(C);if(const auto* X=Planters.Find(I);X&&X->Get()==C)Planters.Remove(I);PendingPlanters.Remove(C);}
void UPlantingSubsystem::RegisterHybridizer(USeedHybridBuildingComponent* C){const FString I=BuildingId(C);if(!C||I.IsEmpty()||!bReady){if(C)PendingHybridizers.AddUnique(C);return;}Hybridizers.Add(I,C);UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());FSeedHybridBuildingState St=S&&S->Hybridizers.Contains(I)?S->Hybridizers[I]:FSeedHybridBuildingState();St.BuildingUniqueId=I;C->Server_ApplyState(St);}
void UPlantingSubsystem::UnregisterHybridizer(USeedHybridBuildingComponent* C){const FString I=BuildingId(C);if(const auto* X=Hybridizers.Find(I);X&&X->Get()==C)Hybridizers.Remove(I);PendingHybridizers.Remove(C);}
void UPlantingSubsystem::ApplyPlanterState(const FString& I,const FPlantingBuildingState& St){if(UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))S->Planters.Add(I,St);if(const auto* C=Planters.Find(I);C&&C->IsValid())C->Get()->Server_ApplyState(St);}
void UPlantingSubsystem::ApplyHybridState(const FString& I,const FSeedHybridBuildingState& St){if(UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))S->Hybridizers.Add(I,St);if(const auto* C=Hybridizers.Find(I);C&&C->IsValid())C->Get()->Server_ApplyState(St);}

void UPlantingSubsystem::ApplyTransactionWorldState(const FPlantingTransactionJournal& Journal,
	const bool bCommitted)
{
	UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame) return;
	const bool bStateExists = bCommitted ? Journal.bCommittedStateExists : Journal.bPreviousStateExists;
	if (Journal.Target == EPlantingTransactionTarget::Planter)
	{
		if (bStateExists)
		{
			ApplyPlanterState(Journal.BuildingUniqueId,
				bCommitted ? Journal.CommittedPlanterState : Journal.PreviousPlanterState);
		}
		else
		{
			SaveGame->Planters.Remove(Journal.BuildingUniqueId);
			if (const auto* Component = Planters.Find(Journal.BuildingUniqueId); Component && Component->IsValid())
			{
				FPlantingBuildingState Empty;
				Empty.BuildingUniqueId = Journal.BuildingUniqueId;
				Component->Get()->Server_ApplyState(Empty);
			}
		}
		return;
	}
	if (bStateExists)
	{
		ApplyHybridState(Journal.BuildingUniqueId,
			bCommitted ? Journal.CommittedHybridState : Journal.PreviousHybridState);
	}
	else
	{
		SaveGame->Hybridizers.Remove(Journal.BuildingUniqueId);
		if (const auto* Component = Hybridizers.Find(Journal.BuildingUniqueId); Component && Component->IsValid())
		{
			FSeedHybridBuildingState Empty;
			Empty.BuildingUniqueId = Journal.BuildingUniqueId;
			Component->Get()->Server_ApplyState(Empty);
		}
	}
}

bool UPlantingSubsystem::HasPendingBuildingTransaction(const FString& BuildingUniqueId) const
{
	if (ActiveBuildingOperations.Contains(BuildingUniqueId)) return true;
	const UPlantingSaveGame* SaveGame = const_cast<UPlantingSubsystem*>(this)
		->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame) return false;
	for (const TPair<FString, FPlantingTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		if (Pair.Value.BuildingUniqueId == BuildingUniqueId) return true;
	}
	return false;
}

void UPlantingSubsystem::BeginTransaction(const FUniqueNetIdRepl& UserId,
	FPlantingTransactionJournal Journal, const EPlantingOperationResult SuccessResult,
	const FString& ResultItemId, const int64 ResultCount, const FPlantingOperationCallback& Callback)
{
	UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame || !UserId.IsValid() || Journal.BuildingUniqueId.IsEmpty()
		|| Journal.InventorySlot < 0 || Journal.InventoryChange.ItemId.IsEmpty()
		|| Journal.InventoryChange.Count == 0)
	{
		if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
		return;
	}
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.UserKey = RobotPlayerIdentity::MakeKey(UserId);
	Journal.Phase = EPlantingTransactionPhase::Prepared;
	SaveGame->PendingTransactions.Add(Journal.TransactionId, Journal);
	ApplyTransactionWorldState(Journal, true);
	ActiveBuildingOperations.Add(Journal.BuildingUniqueId);
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	SaveWorld([WeakThis, UserId, Journal, SuccessResult, ResultItemId, ResultCount, Callback](const bool bSaved)
	{
		UPlantingSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem)
		{
			if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
			return;
		}
		if (!bSaved)
		{
			if (UPlantingSaveGame* Current = Subsystem->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))
			{
				Current->PendingTransactions.Remove(Journal.TransactionId);
				Subsystem->ApplyTransactionWorldState(Journal, false);
			}
			Subsystem->ActiveBuildingOperations.Remove(Journal.BuildingUniqueId);
			if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
			return;
		}
		Subsystem->ProcessTransaction(UserId, Journal.TransactionId, SuccessResult,
			ResultItemId, ResultCount, Callback);
	});
}

void UPlantingSubsystem::ProcessTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const EPlantingOperationResult SuccessResult,
	const FString& ResultItemId, const int64 ResultCount, const FPlantingOperationCallback& Callback)
{
	UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	FPlantingTransactionJournal* Journal = SaveGame ? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Journal || !Inventory || !RobotPlayerIdentity::MatchesStoredKey(Journal->UserKey, UserId))
	{
		if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
		return;
	}
	ActiveBuildingOperations.Add(Journal->BuildingUniqueId);
	if (Journal->Phase == EPlantingTransactionPhase::InventoryCommitted)
	{
		FinishTransaction(UserId, TransactionId, SuccessResult, ResultItemId, ResultCount, Callback);
		return;
	}
	const int32 InventorySlot = Journal->InventorySlot;
	const FItemData InventoryChange = Journal->InventoryChange;
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	Inventory->ApplyInventoryTransaction(UserId, TransactionId, InventorySlot, InventoryChange,
		[WeakThis, UserId, TransactionId, SuccessResult, ResultItemId, ResultCount, Callback](const bool bInventorySaved)
		{
			UPlantingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
				return;
			}
			if (!bInventorySaved)
			{
				Subsystem->RollbackPreparedTransaction(UserId, TransactionId,
					[Callback](EPlantingOperationResult, const FString&, int64)
					{
						if (Callback) Callback(EPlantingOperationResult::InventoryRejected, FString(), 0);
					});
				return;
			}
			UPlantingSaveGame* Current = Subsystem->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
			FPlantingTransactionJournal* CurrentJournal = Current
				? Current->PendingTransactions.Find(TransactionId) : nullptr;
			if (!CurrentJournal)
			{
				if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
				return;
			}
			CurrentJournal->Phase = EPlantingTransactionPhase::InventoryCommitted;
			Subsystem->SaveWorld([WeakThis, UserId, TransactionId, SuccessResult,
				ResultItemId, ResultCount, Callback](const bool bWorldSaved)
			{
				if (UPlantingSubsystem* CurrentSubsystem = WeakThis.Get())
				{
					if (bWorldSaved)
					{
						CurrentSubsystem->FinishTransaction(UserId, TransactionId, SuccessResult,
							ResultItemId, ResultCount, Callback);
						return;
					}
					if (UPlantingSaveGame* RetrySave = CurrentSubsystem
						->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))
					{
						if (FPlantingTransactionJournal* RetryJournal =
							RetrySave->PendingTransactions.Find(TransactionId))
						{
							RetryJournal->Phase = EPlantingTransactionPhase::Prepared;
							CurrentSubsystem->ActiveBuildingOperations.Remove(RetryJournal->BuildingUniqueId);
						}
					}
					CurrentSubsystem->ScheduleTransactionRetry(UserId, TransactionId, Callback);
				}
				if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
			});
		}, true);
}

void UPlantingSubsystem::FinishTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const EPlantingOperationResult SuccessResult,
	const FString& ResultItemId, const int64 ResultCount, const FPlantingOperationCallback& Callback)
{
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Inventory)
	{
		if (UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))
		{
			if (const FPlantingTransactionJournal* Journal = SaveGame->PendingTransactions.Find(TransactionId))
			{
				ActiveBuildingOperations.Remove(Journal->BuildingUniqueId);
			}
		}
		ScheduleTransactionRetry(UserId, TransactionId, Callback);
		if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
		return;
	}
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	Inventory->FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, TransactionId, SuccessResult, ResultItemId, ResultCount, Callback](const bool bFinalized)
		{
			UPlantingSubsystem* Subsystem = WeakThis.Get();
			UPlantingSaveGame* SaveGame = Subsystem
				? Subsystem->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()) : nullptr;
			FPlantingTransactionJournal Journal;
			if (!Subsystem || !SaveGame || !bFinalized
				|| !SaveGame->PendingTransactions.RemoveAndCopyValue(TransactionId, Journal))
			{
				if (Subsystem)
				{
					if (SaveGame)
					{
						if (const FPlantingTransactionJournal* Pending =
							SaveGame->PendingTransactions.Find(TransactionId))
						{
							Subsystem->ActiveBuildingOperations.Remove(Pending->BuildingUniqueId);
						}
					}
					Subsystem->ScheduleTransactionRetry(UserId, TransactionId, Callback);
				}
				if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
				return;
			}
			Subsystem->TransactionRetryCounts.Remove(TransactionId);
			Subsystem->SaveWorld([WeakThis, UserId, Journal, SuccessResult,
				ResultItemId, ResultCount, Callback](const bool bJournalCleared)
			{
				if (UPlantingSubsystem* CurrentSubsystem = WeakThis.Get())
				{
					if (!bJournalCleared)
					{
						if (UPlantingSaveGame* CurrentSave = CurrentSubsystem
							->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))
						{
							CurrentSave->PendingTransactions.Add(Journal.TransactionId, Journal);
						}
						CurrentSubsystem->ScheduleTransactionRetry(UserId, Journal.TransactionId, Callback);
					}
					CurrentSubsystem->ActiveBuildingOperations.Remove(Journal.BuildingUniqueId);
				}
				if (Callback)
				{
					Callback(bJournalCleared ? SuccessResult : EPlantingOperationResult::Invalid,
						bJournalCleared ? ResultItemId : FString(), bJournalCleared ? ResultCount : 0);
				}
			});
		});
}

void UPlantingSubsystem::RollbackPreparedTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FPlantingOperationCallback& Callback)
{
	UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	FPlantingTransactionJournal Journal;
	const FPlantingTransactionJournal* Pending = SaveGame
		? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	if (!SaveGame || !Pending || !RobotPlayerIdentity::MatchesStoredKey(Pending->UserKey, UserId))
	{
		if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
		return;
	}
	SaveGame->PendingTransactions.RemoveAndCopyValue(TransactionId, Journal);
	TransactionRetryCounts.Remove(TransactionId);
	ApplyTransactionWorldState(Journal, false);
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	SaveWorld([WeakThis, UserId, Journal, Callback](const bool bSaved)
	{
		if (UPlantingSubsystem* Subsystem = WeakThis.Get())
		{
			if (!bSaved)
			{
				if (UPlantingSaveGame* Current = Subsystem->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))
				{
					Current->PendingTransactions.Add(Journal.TransactionId, Journal);
					Subsystem->ApplyTransactionWorldState(Journal, true);
				}
				Subsystem->ScheduleTransactionRetry(UserId, Journal.TransactionId, Callback);
			}
			Subsystem->ActiveBuildingOperations.Remove(Journal.BuildingUniqueId);
		}
		if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
	});
}

void UPlantingSubsystem::ScheduleTransactionRetry(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FPlantingOperationCallback& Callback)
{
	UWorld* World = GetWorld();
	if (!World || !UserId.IsValid() || TransactionId.IsEmpty()) return;
	int32& RetryCount = TransactionRetryCounts.FindOrAdd(TransactionId);
	if (RetryCount >= MaxPlantingTransactionRetries)
	{
		UE_LOG(LogTemp, Error,
			TEXT("种植事务存档重试超时，清理未完成日志并释放建筑锁等待登录恢复。TransactionId=%s"),
			*TransactionId);
		TransactionRetryCounts.Remove(TransactionId);
		if (UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()))
		{
			if (const FPlantingTransactionJournal* Journal =
				SaveGame->PendingTransactions.Find(TransactionId))
			{
				ActiveBuildingOperations.Remove(Journal->BuildingUniqueId);
			}
			SaveGame->PendingTransactions.Remove(TransactionId);
		}
		if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
		RecoverPlayerTransactions(UserId);
		return;
	}
	++RetryCount;
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	FTimerDelegate Retry;
	// 续接回调随重试一起传入，保证恢复链上的后续日志继续处理。
	Retry.BindLambda([WeakThis, UserId, TransactionId, Callback]()
	{
		UPlantingSubsystem* Subsystem = WeakThis.Get();
		UPlantingSaveGame* SaveGame = Subsystem
			? Subsystem->GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()) : nullptr;
		const FPlantingTransactionJournal* Journal = SaveGame
			? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
		if (!Subsystem || !Journal)
		{
			if (Callback) Callback(EPlantingOperationResult::Invalid, FString(), 0);
			return;
		}
		if (Subsystem->ActiveBuildingOperations.Contains(Journal->BuildingUniqueId))
		{
			Subsystem->ScheduleTransactionRetry(UserId, TransactionId, Callback);
			return;
		}
		Subsystem->ProcessTransaction(UserId, TransactionId,
			EPlantingOperationResult::Accepted, FString(), 0, Callback);
	});
	FTimerHandle RetryHandle;
	World->GetTimerManager().SetTimer(RetryHandle, Retry, 1.0f, false);
}

void UPlantingSubsystem::RecoverPlayerTransactions(const FUniqueNetIdRepl& UserId)
{
	const UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame) return;
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	FString TransactionId;
	for (const TPair<FString, FPlantingTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		if (Pair.Value.UserKey == UserKey
			&& !ActiveBuildingOperations.Contains(Pair.Value.BuildingUniqueId))
		{
			TransactionId = Pair.Key;
			break;
		}
	}
	if (TransactionId.IsEmpty()) return;
	const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);
	ProcessTransaction(UserId, TransactionId, EPlantingOperationResult::Accepted, FString(), 0,
		[WeakThis, UserId](const EPlantingOperationResult Result, const FString&, int64)
		{
			if (Result == EPlantingOperationResult::Accepted)
			{
				if (UPlantingSubsystem* Subsystem = WeakThis.Get())
				{
					Subsystem->RecoverPlayerTransactions(UserId);
				}
			}
		});
}
void UPlantingSubsystem::Server_RemoveBuildingState(const FString& I){if(HasPendingBuildingTransaction(I))return;if(UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl())){S->Planters.Remove(I);S->Hybridizers.Remove(I);SaveWorld();}ActiveBuildingOperations.Remove(I);Planters.Remove(I);Hybridizers.Remove(I);}
bool UPlantingSubsystem::IsBuildingWorking(const FString& I) {if(HasPendingBuildingTransaction(I))return true;const UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());if(!S)return false;if(const FPlantingBuildingState* P=S->Planters.Find(I))if(P->bGrowing||!P->Seed.ItemId.IsEmpty())return true;if(const FSeedHybridBuildingState* H=S->Hybridizers.Find(I))return H->bRunning||H->bFinished||H->SeedA.Count>0||H->SeedB.Count>0;return false;}

void UPlantingSubsystem::Server_Plant(ARobotPlayerState* Player, UPlantingBuildingComponent* Component,
	const int32 Slot, const FPlantingOperationCallback& Callback)
{
	UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	UInventoryComponent* InventoryComponent = Player
		? Player->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FString Id = BuildingId(Component);
	const FItemData* Source = SlotItem(InventoryComponent, Slot);
	FPlantingConfig Config;
	if (!bReady || !SaveGame || !Player || !Player->HasAuthority()
		|| !Player->CanPerformGameplayActions() || !Component
		|| !Component->Server_IsWithinAccessRange(Player->GetPawn()) || Id.IsEmpty()
		|| HasPendingBuildingTransaction(Id) || SaveGame->Planters.Contains(Id) || !Source
		|| !GetConfig() || !GetConfig()->GetPlantingBySeed(Source->ItemId, Config))
	{
		Callback(EPlantingOperationResult::Invalid, FString(), 0);
		return;
	}
	FPlantingBuildingState Committed;
	Committed.BuildingUniqueId = Id;
	Committed.PlantingId = Config.Id;
	Committed.Seed = *Source;
	Committed.Seed.Count = 1;
	Committed.bGrowing = true;
	Committed.StartUnixSeconds = GetNow();
	Committed.ReadyUnixSeconds = Committed.StartUnixSeconds + Config.GrowthSeconds;
	FPlantingTransactionJournal Journal;
	Journal.BuildingUniqueId = Id;
	Journal.Target = EPlantingTransactionTarget::Planter;
	Journal.bCommittedStateExists = true;
	Journal.CommittedPlanterState = Committed;
	Journal.InventorySlot = Slot;
	Journal.InventoryChange = *Source;
	Journal.InventoryChange.Count = -1;
	BeginTransaction(Player->GetUniqueId(), Journal, EPlantingOperationResult::Accepted,
		Source->ItemId, 1, Callback);
}

void UPlantingSubsystem::Server_UseAccelerator(ARobotPlayerState* Player,
	UPlantingBuildingComponent* Component, const int32 Slot, const FPlantingOperationCallback& Callback)
{
	UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UInventoryComponent* InventoryComponent = Player
		? Player->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FString Id = BuildingId(Component);
	const FPlantingBuildingState* State = SaveGame ? SaveGame->Planters.Find(Id) : nullptr;
	const FItemData* Source = SlotItem(InventoryComponent, Slot);
	FItemConfig Item;
	FItemTypeConfig Type;
	FRareConfig Rare;
	if (!Player || !Player->HasAuthority() || !Player->CanPerformGameplayActions() || !Component
		|| !Component->Server_IsWithinAccessRange(Player->GetPawn()) || Id.IsEmpty()
		|| HasPendingBuildingTransaction(Id) || !State || !State->bGrowing || !Source || !Inventory
		|| !Inventory->GetItemConfigsByItemId(Source->ItemId, Item, Type, Rare)
		|| Item.Type != FString::FromInt(UItemType::PlantAccelerator))
	{
		Callback(EPlantingOperationResult::Invalid, FString(), 0);
		return;
	}
	if (GetNow() >= State->ReadyUnixSeconds)
	{
		Callback(EPlantingOperationResult::AlreadyMature, FString(), 0);
		return;
	}
	FPlantingBuildingState Committed = *State;
	Committed.ReadyUnixSeconds = FMath::Max(GetNow(),
		Committed.ReadyUnixSeconds - ParseSeconds(Item.Data1));
	Committed.AcceleratorMutationChance = FMath::Clamp(
		Committed.AcceleratorMutationChance + ParsePercent(Item.Data2), 0.0f, 100.0f);
	FPlantingTransactionJournal Journal;
	Journal.BuildingUniqueId = Id;
	Journal.Target = EPlantingTransactionTarget::Planter;
	Journal.bPreviousStateExists = true;
	Journal.bCommittedStateExists = true;
	Journal.PreviousPlanterState = *State;
	Journal.CommittedPlanterState = Committed;
	Journal.InventorySlot = Slot;
	Journal.InventoryChange = *Source;
	Journal.InventoryChange.Count = -1;
	BeginTransaction(Player->GetUniqueId(), Journal, EPlantingOperationResult::Accepted,
		Source->ItemId, 1, Callback);
}

void UPlantingSubsystem::Server_Harvest(ARobotPlayerState* Player,
	UPlantingBuildingComponent* Component, const int32 Slot, const FPlantingOperationCallback& Callback)
{
	UPlantingSaveGame* SaveGame = GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());
	const FString Id = BuildingId(Component);
	const FPlantingBuildingState* State = SaveGame ? SaveGame->Planters.Find(Id) : nullptr;
	FPlantingConfig Config;
	if (!Player || !Player->HasAuthority() || !Player->CanPerformGameplayActions() || !Component
		|| !Component->Server_IsWithinAccessRange(Player->GetPawn()) || Slot < 0 || Id.IsEmpty()
		|| HasPendingBuildingTransaction(Id) || !State || !GetConfig()
		|| !GetConfig()->GetPlantingById(State->PlantingId, Config))
	{
		Callback(EPlantingOperationResult::NotFound, FString(), 0);
		return;
	}
	if (GetNow() < State->ReadyUnixSeconds)
	{
		Callback(EPlantingOperationResult::NotReady, FString(), 0);
		return;
	}
	const UTimeSubsystem* Time = GetGameInstance()->GetSubsystem<UTimeSubsystem>();
	const FName Season = Time ? Time->GetCalendarSnapshot().SeasonId : NAME_None;
	const float Chance = Season == Config.MutationSeason
		? FMath::Clamp(Config.MutationChancePercent + State->AcceleratorMutationChance, 0.0f, 100.0f)
		: 0.0f;
	const bool bMutated = !Config.MutatedItemId.IsEmpty()
		&& FMath::FRandRange(0.0f, 100.0f) < Chance;
	const FString Result = bMutated ? Config.MutatedItemId : Config.MatureItemId;
	FPlantingTransactionJournal Journal;
	Journal.BuildingUniqueId = Id;
	Journal.Target = EPlantingTransactionTarget::Planter;
	Journal.bPreviousStateExists = true;
	Journal.PreviousPlanterState = *State;
	Journal.bCommittedStateExists = false;
	Journal.InventorySlot = Slot;
	Journal.InventoryChange.Slot = Slot;
	Journal.InventoryChange.ItemId = Result;
	Journal.InventoryChange.Count = Config.HarvestCount;
	BeginTransaction(Player->GetUniqueId(), Journal, EPlantingOperationResult::Mature,
		Result, Config.HarvestCount, Callback);
}

void UPlantingSubsystem::Server_PutHybridSeed(ARobotPlayerState* P,USeedHybridBuildingComponent* C,int32 InventorySlot,int32 HybridSlot,const FPlantingOperationCallback& Done)
{
	UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl()); UInventoryComponent* IC=P?P->GetComponentByClass<UInventoryComponent>():nullptr; const FString I=BuildingId(C); const FItemData* Src=SlotItem(IC,InventorySlot);
	FPlantingConfig SeedConfig; const bool bHadOldState=S&&S->Hybridizers.Contains(I); FSeedHybridBuildingState Old=bHadOldState?S->Hybridizers[I]:FSeedHybridBuildingState(); Old.BuildingUniqueId=I;
	if(!S||!P||!P->HasAuthority()||!P->CanPerformGameplayActions()||!C||!C->Server_IsWithinAccessRange(P->GetPawn())||I.IsEmpty()||HasPendingBuildingTransaction(I)||!Src||(HybridSlot!=0&&HybridSlot!=1)||Old.bRunning||Old.bFinished||!GetConfig()||!GetConfig()->GetPlantingBySeed(Src->ItemId,SeedConfig)||(HybridSlot==0?Old.SeedA.Count>0:Old.SeedB.Count>0)){Done(EPlantingOperationResult::Invalid,FString(),0);return;}
	FSeedHybridBuildingState New=Old;FItemData Held=*Src;Held.Count=1;if(HybridSlot==0)New.SeedA=Held;else New.SeedB=Held;
	FPlantingTransactionJournal Journal;Journal.BuildingUniqueId=I;Journal.Target=EPlantingTransactionTarget::Hybridizer;Journal.bPreviousStateExists=bHadOldState;Journal.bCommittedStateExists=true;Journal.PreviousHybridState=Old;Journal.CommittedHybridState=New;Journal.InventorySlot=InventorySlot;Journal.InventoryChange=*Src;Journal.InventoryChange.Count=-1;
	BeginTransaction(P->GetUniqueId(),Journal,EPlantingOperationResult::Accepted,Src->ItemId,1,Done);
}

void UPlantingSubsystem::Server_TakeHybridSeed(ARobotPlayerState* P,USeedHybridBuildingComponent* C,int32 HybridSlot,int32 InventorySlot,const FPlantingOperationCallback& Done)
{
	if (!P || !P->HasAuthority() || !P->CanPerformGameplayActions() || !C || !C->Server_IsWithinAccessRange(P->GetPawn()) || InventorySlot < 0) { Done(EPlantingOperationResult::Invalid,FString(),0); return; }
	UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());const FString I=BuildingId(C);FSeedHybridBuildingState* State=S?S->Hybridizers.Find(I):nullptr;if(I.IsEmpty()||HasPendingBuildingTransaction(I)||!State||State->bRunning||State->bFinished||(HybridSlot!=0&&HybridSlot!=1)){Done(EPlantingOperationResult::Invalid,FString(),0);return;}const FItemData Held=HybridSlot==0?State->SeedA:State->SeedB;if(Held.Count<=0){Done(EPlantingOperationResult::NotFound,FString(),0);return;}FSeedHybridBuildingState New=*State;if(HybridSlot==0)New.SeedA=FItemData();else New.SeedB=FItemData();FPlantingTransactionJournal Journal;Journal.BuildingUniqueId=I;Journal.Target=EPlantingTransactionTarget::Hybridizer;Journal.bPreviousStateExists=true;Journal.bCommittedStateExists=true;Journal.PreviousHybridState=*State;Journal.CommittedHybridState=New;Journal.InventorySlot=InventorySlot;Journal.InventoryChange=Held;Journal.InventoryChange.Slot=InventorySlot;BeginTransaction(P->GetUniqueId(),Journal,EPlantingOperationResult::Accepted,Held.ItemId,Held.Count,Done);
}

EPlantingOperationResult UPlantingSubsystem::Server_StartHybrid(USeedHybridBuildingComponent* C)
{
	UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());const FString I=BuildingId(C);FSeedHybridBuildingState* Ptr=S?S->Hybridizers.Find(I):nullptr;if(I.IsEmpty()||HasPendingBuildingTransaction(I)||!Ptr||Ptr->bRunning||Ptr->bFinished||Ptr->SeedA.Count<=0||Ptr->SeedB.Count<=0||Ptr->SeedA.ItemId==Ptr->SeedB.ItemId)return EPlantingOperationResult::Invalid;const FSeedHybridBuildingState Old=*Ptr;FSeedHybridBuildingState New=Old;FSeedHybridConfig Config;const bool Found=GetConfig()&&GetConfig()->GetHybridBySeeds(New.SeedA.ItemId,New.SeedB.ItemId,Config);New.SeedA.Count=0;New.SeedB.Count=0;New.bRunning=true;New.bFinished=false;New.bSuccess=Found&&FMath::FRandRange(0.f,100.f)<Config.SuccessChancePercent;New.ResultItemId=New.bSuccess?Config.ResultItemId:FString();New.ReadyUnixSeconds=GetNow()+(Found?Config.HybridSeconds:60);ActiveBuildingOperations.Add(I);ApplyHybridState(I,New);const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);SaveWorld([WeakThis,I,Old](const bool bSaved){if(UPlantingSubsystem* Self=WeakThis.Get()){if(!bSaved)Self->ApplyHybridState(I,Old);Self->ActiveBuildingOperations.Remove(I);}});return EPlantingOperationResult::Accepted;
}

void UPlantingSubsystem::Server_CollectHybrid(ARobotPlayerState* P,USeedHybridBuildingComponent* C,int32 InventorySlot,const FPlantingOperationCallback& Done)
{
	if (!P || !P->HasAuthority() || !P->CanPerformGameplayActions() || !C || !C->Server_IsWithinAccessRange(P->GetPawn()) || InventorySlot < 0) { Done(EPlantingOperationResult::Invalid,FString(),0); return; }
	UPlantingSaveGame* S=GetSaveGame<UPlantingSaveGame>(FUniqueNetIdRepl());const FString I=BuildingId(C);FSeedHybridBuildingState* Ptr=S?S->Hybridizers.Find(I):nullptr;if(I.IsEmpty()||HasPendingBuildingTransaction(I)||!Ptr||(!Ptr->bRunning&&!Ptr->bFinished)){Done(EPlantingOperationResult::NotFound,FString(),0);return;}if(Ptr->bRunning&&GetNow()<Ptr->ReadyUnixSeconds){Done(EPlantingOperationResult::NotReady,FString(),0);return;}FSeedHybridBuildingState Old=*Ptr;Old.bRunning=false;Old.bFinished=true;if(!Old.bSuccess||Old.ResultItemId.IsEmpty()){ActiveBuildingOperations.Add(I);FSeedHybridBuildingState Empty;Empty.BuildingUniqueId=I;ApplyHybridState(I,Empty);const TWeakObjectPtr<UPlantingSubsystem> WeakThis(this);SaveWorld([WeakThis,I,Old,Done](const bool Saved){if(UPlantingSubsystem* Self=WeakThis.Get()){if(!Saved)Self->ApplyHybridState(I,Old);Self->ActiveBuildingOperations.Remove(I);}Done(Saved?EPlantingOperationResult::Mature:EPlantingOperationResult::Invalid,FString(),0);});return;}FPlantingTransactionJournal Journal;Journal.BuildingUniqueId=I;Journal.Target=EPlantingTransactionTarget::Hybridizer;Journal.bPreviousStateExists=true;Journal.PreviousHybridState=Old;Journal.bCommittedStateExists=false;Journal.InventorySlot=InventorySlot;Journal.InventoryChange.Slot=InventorySlot;Journal.InventoryChange.ItemId=Old.ResultItemId;Journal.InventoryChange.Count=1;BeginTransaction(P->GetUniqueId(),Journal,EPlantingOperationResult::Mature,Old.ResultItemId,1,Done);
}
