#include "CurrencySubsystem.h"

#include "CurrencyComponent.h"
#include "SaveGame/CurrencySaveGame.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Items/Data/ItemConfigDataAsset.h"
#include "Robot/Modules/Items/Data/ItemID.h"
#include "Robot/Modules/Items/Data/ItemType.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/Task/BaseTaskComponent.h"
#include "Robot/Modules/Task/TaskTypes.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"

namespace
{
	const FName CurrencySaveParticipant(TEXT("Currency"));
}

void UCurrencySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UCurrencySubsystem::Deinitialize()
{
	PendingTransactionDeltas.Reset();
	PendingTransactionCallbacks.Reset();
	ActiveBankExchangeUsers.Reset();
	Super::Deinitialize();
}

FString UCurrencySubsystem::MakePendingTransactionKey(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId) const
{
	return RobotPlayerIdentity::MakeKey(UserId) + TEXT("|") + TransactionId;
}

bool UCurrencySubsystem::TryBeginBankExchange(const FUniqueNetIdRepl& UserId)
{
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (UserKey.IsEmpty() || ActiveBankExchangeUsers.Contains(UserKey))
	{
		return false;
	}
	ActiveBankExchangeUsers.Add(UserKey);
	return true;
}

void UCurrencySubsystem::ReleaseBankExchangeLock(const FUniqueNetIdRepl& UserId)
{
	ActiveBankExchangeUsers.Remove(RobotPlayerIdentity::MakeKey(UserId));
}

FString UCurrencySubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_Currency);
}

TSubclassOf<UBaseSaveGame> UCurrencySubsystem::GetSaveGameClass()
{
	return UCurrencySaveGame::StaticClass();
}

ARobotPlayerState* UCurrencySubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || !GetWorld() || !GetWorld()->GetGameState())
	{
		return nullptr;
	}
	for (APlayerState* PlayerState : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(PlayerState);
		if (RobotState && RobotPlayerIdentity::Matches(RobotState->GetUniqueId(), UserId))
		{
			return RobotState;
		}
	}
	return nullptr;
}

int64 UCurrencySubsystem::GetCurrency(const FUniqueNetIdRepl& UserId)
{
	const UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	return SaveGame ? FMath::Max<int64>(0, SaveGame->Currency) : 0;
}

bool UCurrencySubsystem::IsCurrencyLoaded(const FUniqueNetIdRepl& UserId)
{
	return GetSaveGame<UCurrencySaveGame>(UserId) != nullptr;
}

bool UCurrencySubsystem::HasCurrency(const FUniqueNetIdRepl& UserId, const int64 Amount)
{
	return Amount >= 0 && GetCurrency(UserId) >= Amount;
}

void UCurrencySubsystem::GrantCurrency(const FUniqueNetIdRepl& UserId, const int64 Amount,
	const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame || Amount <= 0 || Amount > MAX_int64 - SaveGame->Currency)
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->Currency += Amount;
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		if (UCurrencyComponent* Component = PlayerState->GetComponentByClass<UCurrencyComponent>())
		{
			Component->Server_SetCurrency(SaveGame->Currency);
		}
	}
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, Amount, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
				{
					// 只扣回本次发放的增量，不能用事务开始时的余额覆盖期间其他事务的修改。
					// 余额不足时不做部分扣回，避免把其他事务已成功的余额一并抹掉。
					if (Current->Currency >= Amount)
					{
						Current->Currency -= Amount;
					}
					else
					{
						UE_LOG(LogTemp, Error,
							TEXT("货币发放回滚时余额不足，无法全额撤销，保留当前余额。UserId=%s"),
							*UserId.ToString());
					}
					Subsystem->InitializePlayerCurrency(Subsystem->FindPlayerState(UserId));
				}
			}
		}
		else if (UCurrencySubsystem* Subsystem = WeakThis.Get())
		{
			if (UTaskSubsystem* Tasks = Subsystem->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
			{
				Tasks->Server_NotifyGameplayEvent(UserId, RobotTaskEvents::Currency,
					FString::Printf(TEXT("%lld"), Subsystem->GetCurrency(UserId)));
			}
		}
		if (Callback) Callback(bSaved);
	});
}

bool UCurrencySubsystem::HasAppliedCurrencyTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId)
{
	const UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	return SaveGame && SaveGame->HasAppliedTransaction(TransactionId);
}

bool UCurrencySubsystem::IsMoneyItem(const FString& ItemId) const
{
	if (ItemId.IsEmpty())
	{
		return false;
	}
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Inventory)
	{
		return false;
	}
	FItemConfig ItemConfig;
	FItemTypeConfig ItemTypeConfig;
	FRareConfig RareConfig;
	return Inventory->GetItemConfigsByItemId(ItemId, ItemConfig, ItemTypeConfig, RareConfig)
		&& ItemConfig.Type.Equals(FString::FromInt(UItemType::GetMoney()), ESearchCase::CaseSensitive);
}

void UCurrencySubsystem::InitializePlayerCurrency(ARobotPlayerState* PlayerState)
{
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid())
	{
		return;
	}
	if (UCurrencyComponent* Component = PlayerState->GetComponentByClass<UCurrencyComponent>())
	{
		Component->Server_SetCurrency(GetCurrency(PlayerState->GetUniqueId()));
	}
}

void UCurrencySubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	if (GetSaveGame<UCurrencySaveGame>(UserId))
	{
		InitializePlayerCurrency(FindPlayerState(UserId));
	}
}

void UCurrencySubsystem::ApplyCurrencyTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const int64 Delta, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty() || Delta == 0 || Delta == MIN_int64)
	{
		if (Callback) Callback(false);
		return;
	}
	const FString PendingKey = MakePendingTransactionKey(UserId, TransactionId);
	if (const int64* PendingDelta = PendingTransactionDeltas.Find(PendingKey))
	{
		if (*PendingDelta != Delta)
		{
			if (Callback) Callback(false);
			return;
		}
		if (Callback) PendingTransactionCallbacks.FindOrAdd(PendingKey).Add(Callback);
		return;
	}
	if (SaveGame->HasAppliedTransaction(TransactionId))
	{
		int64 AppliedDelta = 0;
		if (SaveGame->GetAppliedTransactionDelta(TransactionId, AppliedDelta) && AppliedDelta != Delta)
		{
			if (Callback) Callback(false);
			return;
		}
		if (Callback) Callback(true);
		return;
	}
	if ((Delta < 0 && SaveGame->Currency < -Delta)
		|| (Delta > 0 && SaveGame->Currency > MAX_int64 - Delta))
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->Currency += Delta;
	SaveGame->AddAppliedTransaction(TransactionId, Delta);
	PendingTransactionDeltas.Add(PendingKey, Delta);
	if (Callback) PendingTransactionCallbacks.FindOrAdd(PendingKey).Add(Callback);
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		if (UCurrencyComponent* Component = PlayerState->GetComponentByClass<UCurrencyComponent>())
		{
			Component->Server_SetCurrency(SaveGame->Currency);
		}
	}
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, Delta, PendingKey](const bool bSaved)
	{
		TArray<FRobotWriteSaveCallback> Callbacks;
		if (!bSaved)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
				{
					// 只减去本事务的增量，不能用事务开始时的余额覆盖期间其他事务的修改。
					const bool bCanUndo = Delta > 0
						? Current->Currency >= Delta
						: Current->Currency <= MAX_int64 + Delta;
					if (bCanUndo && Current->HasAppliedTransaction(TransactionId))
					{
						Current->Currency -= Delta;
						Current->RemoveAppliedTransaction(TransactionId);
						Subsystem->InitializePlayerCurrency(Subsystem->FindPlayerState(UserId));
					}
					else
					{
						UE_LOG(LogTemp, Error,
							TEXT("货币事务无法安全撤销，保留回执等待恢复。TransactionId=%s"),
							*TransactionId);
					}
				}
			}
		}
		else if (UCurrencySubsystem* Subsystem = WeakThis.Get())
		{
			if (UTaskSubsystem* Tasks = Subsystem->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
			{
				Tasks->Server_NotifyGameplayEvent(UserId, RobotTaskEvents::Currency,
					FString::Printf(TEXT("%lld"), Subsystem->GetCurrency(UserId)));
			}
		}
		if (UCurrencySubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->PendingTransactionDeltas.Remove(PendingKey);
			if (TArray<FRobotWriteSaveCallback>* PendingCallbacks =
				Subsystem->PendingTransactionCallbacks.Find(PendingKey))
			{
				Callbacks = MoveTemp(*PendingCallbacks);
				Subsystem->PendingTransactionCallbacks.Remove(PendingKey);
			}
		}
		for (FRobotWriteSaveCallback& PendingCallback : Callbacks)
		{
			if (PendingCallback) PendingCallback(bSaved);
		}
	});
}

void UCurrencySubsystem::FinalizeCurrencyTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	if (!SaveGame->HasAppliedTransaction(TransactionId))
	{
		if (Callback) Callback(true);
		return;
	}
	int64 FinalizedDelta = 0;
	SaveGame->GetAppliedTransactionDelta(TransactionId, FinalizedDelta);
	SaveGame->RemoveAppliedTransaction(TransactionId);
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, FinalizedDelta, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
				{
					Current->AddAppliedTransaction(TransactionId, FinalizedDelta);
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UCurrencySubsystem::RollbackCurrencyTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const int64 Delta, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame || Delta == 0 || Delta == MIN_int64)
	{
		if (Callback) Callback(false);
		return;
	}
	if (!SaveGame->HasAppliedTransaction(TransactionId))
	{
		if (Callback) Callback(true);
		return;
	}
	int64 AppliedDelta = Delta;
	if (SaveGame->GetAppliedTransactionDelta(TransactionId, AppliedDelta) && AppliedDelta != Delta)
	{
		if (Callback) Callback(false);
		return;
	}
	if ((AppliedDelta > 0 && SaveGame->Currency < AppliedDelta)
		|| (AppliedDelta < 0 && SaveGame->Currency > MAX_int64 + AppliedDelta))
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->Currency -= AppliedDelta;
	SaveGame->RemoveAppliedTransaction(TransactionId);
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		if (UCurrencyComponent* Component = PlayerState->GetComponentByClass<UCurrencyComponent>())
		{
			Component->Server_SetCurrency(SaveGame->Currency);
		}
	}
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, AppliedDelta, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
				{
					if ((AppliedDelta > 0 && Current->Currency > MAX_int64 - AppliedDelta)
						|| (AppliedDelta < 0 && Current->Currency < -AppliedDelta))
					{
						UE_LOG(LogTemp, Error,
							TEXT("货币回滚补偿溢出，保留当前余额等待恢复。TransactionId=%s"),
							*TransactionId);
					}
					else
					{
						Current->Currency += AppliedDelta;
						Current->AddAppliedTransaction(TransactionId, AppliedDelta);
						Subsystem->InitializePlayerCurrency(Subsystem->FindPlayerState(UserId));
					}
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UCurrencySubsystem::ExecuteBankExchange(const FUniqueNetIdRepl& UserId, const bool bDeposit,
	const int64 Count, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!SaveGame || !Inventory || !Inventory->IsInventoryLoaded(UserId) || Count <= 0)
	{
		if (Callback) Callback(false);
		return;
	}
	// 同一玩家在飞兑换只允许一笔，防止双击生成两笔日志、重复派彩。
	if (!TryBeginBankExchange(UserId))
	{
		if (Callback) Callback(false);
		return;
	}
	// 所有终止路径都会触发该回调，统一在这里释放锁，避免任何分支遗漏导致锁泄漏。
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	const FRobotWriteSaveCallback GuardedCallback = [WeakThis, UserId, Callback](const bool bSucceeded)
	{
		if (UCurrencySubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->ReleaseBankExchangeLock(UserId);
		}
		if (Callback) Callback(bSucceeded);
	};
	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	FBankExchangeJournal& Journal = SaveGame->PendingBankExchanges.Add(TransactionId);
	Journal.TransactionId = TransactionId;
	Journal.bDeposit = bDeposit;
	Journal.Count = Count;
	Journal.MoneyItemValue = Inventory->GetTotalValue(UItemID::GetMoney());
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, GuardedCallback](const bool bSaved)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				if (!bSaved)
				{
					if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
					{
						Current->PendingBankExchanges.Remove(TransactionId);
					}
					if (GuardedCallback) GuardedCallback(false);
					return;
				}
				Subsystem->ContinueBankExchange(UserId, TransactionId, GuardedCallback);
			}
		});
}

void UCurrencySubsystem::ContinueBankExchange(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	FBankExchangeJournal* Journal = SaveGame ? SaveGame->PendingBankExchanges.Find(TransactionId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!SaveGame || !Journal || !Inventory)
	{
		if (Callback) Callback(false);
		return;
	}
	const int64 CurrencyDelta = Journal->bDeposit ? Journal->Count : -Journal->Count;
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	if (!HasAppliedCurrencyTransaction(UserId, TransactionId))
	{
		ApplyCurrencyTransaction(UserId, TransactionId, CurrencyDelta,
			[WeakThis, UserId, TransactionId, Callback](const bool bApplied)
			{
				if (UCurrencySubsystem* Subsystem = WeakThis.Get())
				{
					if (bApplied) Subsystem->ContinueBankExchange(UserId, TransactionId, Callback);
					else Subsystem->AbortBankExchange(UserId, TransactionId, Callback);
				}
			});
		return;
	}
	if (Journal->bInventoryCommitted)
	{
		FinalizeBankExchange(UserId, TransactionId, Callback);
		return;
	}
	if (Inventory->HasAppliedInventoryTransaction(UserId, TransactionId))
	{
		Journal->bInventoryCommitted = true;
		Server_SaveSaveGame(UserId, SaveGame,
			[WeakThis, UserId, TransactionId, Callback](const bool bSaved)
			{
				if (UCurrencySubsystem* Subsystem = WeakThis.Get())
				{
					if (bSaved) Subsystem->FinalizeBankExchange(UserId, TransactionId, Callback);
					else if (Callback) Callback(false);
				}
			});
		return;
	}
	FItemData Change;
	Change.ItemId = UItemID::GetMoney();
	Change.Count = Journal->bDeposit ? -Journal->Count : Journal->Count;
	Change.Value = Journal->MoneyItemValue;
	TArray<FItemData> Changes{Change};
	Inventory->ApplyInventoryBatchTransaction(UserId, TransactionId, Changes,
		[WeakThis, UserId, TransactionId, Callback](const bool bApplied)
		{
			UCurrencySubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem) return;
			if (!bApplied)
			{
				Subsystem->AbortBankExchange(UserId, TransactionId, Callback);
				return;
			}
			UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId);
			FBankExchangeJournal* CurrentJournal = Current
				? Current->PendingBankExchanges.Find(TransactionId) : nullptr;
			if (!Current || !CurrentJournal)
			{
				if (Callback) Callback(false);
				return;
			}
			CurrentJournal->bInventoryCommitted = true;
			Subsystem->Server_SaveSaveGame(UserId, Current,
				[WeakThis, UserId, TransactionId, Callback](const bool bSaved)
				{
					if (UCurrencySubsystem* CurrentSubsystem = WeakThis.Get())
					{
						if (bSaved) CurrentSubsystem->FinalizeBankExchange(UserId, TransactionId, Callback);
						else if (Callback) Callback(false);
					}
				});
		});
}

void UCurrencySubsystem::AbortBankExchange(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	const FBankExchangeJournal* Journal = SaveGame ? SaveGame->PendingBankExchanges.Find(TransactionId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!SaveGame || !Journal || !Inventory)
	{
		if (Callback) Callback(false);
		return;
	}
	const int64 CurrencyDelta = Journal->bDeposit ? Journal->Count : -Journal->Count;
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	const auto RollbackCurrency = [WeakThis, UserId, TransactionId, CurrencyDelta, Callback]()
	{
		if (UCurrencySubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->RollbackCurrencyTransaction(UserId, TransactionId, CurrencyDelta,
				[WeakThis, UserId, TransactionId, Callback](const bool bRolledBack)
				{
					UCurrencySubsystem* CurrentSubsystem = WeakThis.Get();
					UCurrencySaveGame* Current = CurrentSubsystem
						? CurrentSubsystem->GetSaveGame<UCurrencySaveGame>(UserId) : nullptr;
					if (!CurrentSubsystem || !Current || !bRolledBack)
					{
						if (Callback) Callback(false);
						return;
					}
					Current->PendingBankExchanges.Remove(TransactionId);
					CurrentSubsystem->Server_SaveSaveGame(UserId, Current, Callback);
				});
		}
	};
	if (Inventory->HasAppliedInventoryTransaction(UserId, TransactionId))
	{
		Inventory->RollbackInventoryBatchTransaction(UserId, TransactionId, TArray<FItemData>(),
			[RollbackCurrency, Callback](const bool bRolledBack)
			{
				if (bRolledBack) RollbackCurrency();
				else if (Callback) Callback(false);
			});
		return;
	}
	RollbackCurrency();
}

void UCurrencySubsystem::FinalizeBankExchange(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Inventory)
	{
		if (Callback) Callback(false);
		return;
	}
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Inventory->FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, TransactionId, Callback](const bool bInventoryFinalized)
		{
			UCurrencySubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem || !bInventoryFinalized)
			{
				if (Callback) Callback(false);
				return;
			}
			Subsystem->FinalizeCurrencyTransaction(UserId, TransactionId,
				[WeakThis, UserId, TransactionId, Callback](const bool bCurrencyFinalized)
				{
					UCurrencySubsystem* CurrentSubsystem = WeakThis.Get();
					UCurrencySaveGame* Current = CurrentSubsystem
						? CurrentSubsystem->GetSaveGame<UCurrencySaveGame>(UserId) : nullptr;
					if (!CurrentSubsystem || !Current || !bCurrencyFinalized)
					{
						if (Callback) Callback(false);
						return;
					}
					Current->PendingBankExchanges.Remove(TransactionId);
					CurrentSubsystem->Server_SaveSaveGame(UserId, Current, Callback);
				});
		});
}

void UCurrencySubsystem::RecoverPendingBankExchanges(const FUniqueNetIdRepl& UserId)
{
	const UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame) return;
	TArray<FString> TransactionIds;
	SaveGame->PendingBankExchanges.GetKeys(TransactionIds);
	for (const FString& TransactionId : TransactionIds)
	{
		ContinueBankExchange(UserId, TransactionId, FRobotWriteSaveCallback());
	}
}

int64 UCurrencySubsystem::GetStockEscrow(const FUniqueNetIdRepl& UserId)
{
	const UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	return SaveGame ? FMath::Max<int64>(0, SaveGame->StockEscrow) : 0;
}

void UCurrencySubsystem::ApplyStockInvestment(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const int64 Stake, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty() || Stake <= 0)
	{
		if (Callback) Callback(false);
		return;
	}
	// 幂等：同一事务号已应用过则直接回报成功，参数不一致才判失败。
	if (const int64* AppliedStake = SaveGame->AppliedStockInvestments.Find(TransactionId))
	{
		if (Callback) Callback(*AppliedStake == Stake);
		return;
	}
	if (SaveGame->Currency < Stake || SaveGame->StockEscrow > MAX_int64 - Stake)
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->AppliedStockInvestments.Add(TransactionId, Stake);
	SaveGame->Currency -= Stake;
	SaveGame->StockEscrow += Stake;
	InitializePlayerCurrency(FindPlayerState(UserId));
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, Stake, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UCurrencySubsystem* Subsystem = WeakThis.Get())
				{
					if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
					{
						// 按回执精确撤销本笔：期间若有新投资，托管只会更多、货币只会更少，
						// 因此用 >= / 上限判断而非等值判断，保证资金守恒且不抹掉其他投资。
						const int64* AppliedStake = Current->AppliedStockInvestments.Find(TransactionId);
						if (AppliedStake && *AppliedStake == Stake
							&& Current->StockEscrow >= Stake && Current->Currency <= MAX_int64 - Stake)
						{
							Current->AppliedStockInvestments.Remove(TransactionId);
							Current->StockEscrow -= Stake;
							Current->Currency += Stake;
							Subsystem->InitializePlayerCurrency(Subsystem->FindPlayerState(UserId));
						}
						else
						{
							UE_LOG(LogTemp, Error,
								TEXT("股票投资回滚无法安全撤销，保留回执等待恢复。TransactionId=%s"),
								*TransactionId);
						}
					}
				}
			}
			if (Callback) Callback(bSaved);
		});
}

void UCurrencySubsystem::SettleStockInvestment(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const int64 Payout, const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame || TransactionId.IsEmpty() || Payout < 0)
	{
		if (Callback) Callback(false);
		return;
	}
	// 幂等：同一事务号已结算过则直接回报成功，派彩金额不一致才判失败。
	if (const FStockSettlementReceipt* Applied = SaveGame->AppliedStockSettlements.Find(TransactionId))
	{
		if (Callback) Callback(Applied->Payout == Payout);
		return;
	}
	if (SaveGame->StockEscrow <= 0 || SaveGame->Currency > MAX_int64 - Payout)
	{
		if (Callback) Callback(false);
		return;
	}
	const int64 PreviousEscrow = SaveGame->StockEscrow;
	FStockSettlementReceipt Receipt;
	Receipt.Payout = Payout;
	Receipt.EscrowConsumed = PreviousEscrow;
	SaveGame->AppliedStockSettlements.Add(TransactionId, Receipt);
	SaveGame->StockEscrow = 0;
	SaveGame->Currency += Payout;
	InitializePlayerCurrency(FindPlayerState(UserId));
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, Payout, PreviousEscrow, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UCurrencySubsystem* Subsystem = WeakThis.Get())
				{
					if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
					{
						// 用回执精确撤销：期间发生新投资时托管已非 0，必须按增量加回原托管，
						// 而不是写死为 0，否则会吞掉新投资本金并造成资金不守恒。
						const FStockSettlementReceipt* AppliedReceipt =
							Current->AppliedStockSettlements.Find(TransactionId);
						if (AppliedReceipt && AppliedReceipt->Payout == Payout
							&& Current->Currency >= Payout
							&& Current->StockEscrow <= MAX_int64 - PreviousEscrow)
						{
							Current->AppliedStockSettlements.Remove(TransactionId);
							Current->Currency -= Payout;
							Current->StockEscrow += PreviousEscrow;
							Subsystem->InitializePlayerCurrency(Subsystem->FindPlayerState(UserId));
						}
						else
						{
							UE_LOG(LogTemp, Error,
								TEXT("股票结算回滚无法安全撤销，保留回执等待恢复。TransactionId=%s"),
								*TransactionId);
						}
					}
				}
			}
			if (Callback) Callback(bSaved);
		});
}

void UCurrencySubsystem::RecoverStockEscrow(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UCurrencySaveGame* SaveGame = GetSaveGame<UCurrencySaveGame>(UserId);
	if (!SaveGame || SaveGame->StockEscrow <= 0)
	{
		if (Callback) Callback(SaveGame != nullptr);
		return;
	}
	const int64 Escrow = SaveGame->StockEscrow;
	if (SaveGame->Currency > MAX_int64 - Escrow)
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->StockEscrow = 0;
	SaveGame->Currency += Escrow;
	InitializePlayerCurrency(FindPlayerState(UserId));
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, Escrow, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UCurrencySubsystem* Subsystem = WeakThis.Get())
				{
					if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId);
						Current && Current->StockEscrow == 0 && Current->Currency >= Escrow)
					{
						Current->Currency -= Escrow;
						Current->StockEscrow = Escrow;
						Subsystem->InitializePlayerCurrency(Subsystem->FindPlayerState(UserId));
					}
				}
			}
			if (Callback) Callback(bSaved);
		});
}

void UCurrencySubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(CurrencySaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UCurrencySubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UCurrencySubsystem::OnServerQuitGame);
	Server->OnServerPlayerReady.AddDynamic(this, &UCurrencySubsystem::OnServerPlayerReady);
}

void UCurrencySubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* SaveGame)
	{
		if (!bSucceeded)
		{
			// 区分首次运行与损坏文件：损坏文件先隔离再建空存档，避免空档覆盖原文件。
			EnsureSaveGameAfterLoad(UserId, bSucceeded, bSaveNotFound);
		}
		else if (!Cast<UCurrencySaveGame>(SaveGame) && !GetSaveGame<UCurrencySaveGame>(UserId))
		{
			InitSaveGame(UserId);
		}
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerLoad(UserId, CurrencySaveParticipant,
				GetSaveGame<UCurrencySaveGame>(UserId) != nullptr);
		}
	});
}

void UCurrencySubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (bLoadSucceeded)
	{
		Init(UserId);
		const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
		RecoverStockEscrow(UserId, [WeakThis, UserId](const bool)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->RecoverPendingBankExchanges(UserId);
			}
		});
	}
}

void UCurrencySubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	ServerSaveGame(UserId, [this, UserId](const bool bSaved)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, CurrencySaveParticipant, bSaved);
		}
	});
}
