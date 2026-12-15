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
	Super::Deinitialize();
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
	if (SaveGame->HasAppliedTransaction(TransactionId))
	{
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
	SaveGame->AddAppliedTransaction(TransactionId);
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		if (UCurrencyComponent* Component = PlayerState->GetComponentByClass<UCurrencyComponent>())
		{
			Component->Server_SetCurrency(SaveGame->Currency);
		}
	}
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, Delta, Callback](const bool bSaved)
	{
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
		if (Callback) Callback(bSaved);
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
	SaveGame->RemoveAppliedTransaction(TransactionId);
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
				{
					Current->AddAppliedTransaction(TransactionId);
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
	if ((Delta > 0 && SaveGame->Currency < Delta)
		|| (Delta < 0 && SaveGame->Currency > MAX_int64 + Delta))
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->Currency -= Delta;
	SaveGame->RemoveAppliedTransaction(TransactionId);
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		if (UCurrencyComponent* Component = PlayerState->GetComponentByClass<UCurrencyComponent>())
		{
			Component->Server_SetCurrency(SaveGame->Currency);
		}
	}
	const TWeakObjectPtr<UCurrencySubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId, Delta, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UCurrencySubsystem* Subsystem = WeakThis.Get())
			{
				if (UCurrencySaveGame* Current = Subsystem->GetSaveGame<UCurrencySaveGame>(UserId))
				{
					if ((Delta > 0 && Current->Currency > MAX_int64 - Delta)
						|| (Delta < 0 && Current->Currency < MIN_int64 - Delta))
					{
						UE_LOG(LogTemp, Error,
							TEXT("货币回滚补偿溢出，保留当前余额等待恢复。TransactionId=%s"),
							*TransactionId);
					}
					else
					{
						Current->Currency += Delta;
						Current->AddAppliedTransaction(TransactionId);
						Subsystem->InitializePlayerCurrency(Subsystem->FindPlayerState(UserId));
					}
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
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded, UBaseSaveGame* SaveGame)
	{
		if (!bSucceeded || !Cast<UCurrencySaveGame>(SaveGame)) InitSaveGame(UserId);
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerLoad(UserId, CurrencySaveParticipant,
				GetSaveGame<UCurrencySaveGame>(UserId) != nullptr);
		}
	});
}

void UCurrencySubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (bLoadSucceeded) Init(UserId);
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
