#include "BankActorComponent.h"

#include "CurrencySubsystem.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/Data/ItemID.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "GameFramework/Pawn.h"

UBankActorComponent::UBankActorComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetIsReplicatedByDefault(true);
}

void UBankActorComponent::BeginPlay()
{
	Super::BeginPlay();
}

void UBankActorComponent::Server_AuthorizeBankFromSource(AActor* BankActor, const float DurationSeconds)
{
	if (GetOwner() && GetOwner()->HasAuthority() && IsValid(BankActor))
	{
		AuthorizedBankActor = BankActor;
		AuthorizationExpiresAt = GetWorld() ? GetWorld()->GetTimeSeconds()
			+ FMath::Clamp(DurationSeconds, 0.1f, 60.0f) : 0.0;
	}
}

void UBankActorComponent::Client_BankAuthorized_Implementation(AActor* BankActor, const float DurationSeconds)
{
	AuthorizedBankActor = BankActor;
	AuthorizationExpiresAt = GetWorld() ? GetWorld()->GetTimeSeconds()
		+ FMath::Clamp(DurationSeconds, 0.1f, 60.0f) : 0.0;
	OnBankAuthorized.Broadcast(BankActor);
}

void UBankActorComponent::Req_DepositMoneyItems(const int64 Count)
{
	Req_Exchange(true, Count);
}

void UBankActorComponent::Req_WithdrawMoneyItems(const int64 Count)
{
	Req_Exchange(false, Count);
}

void UBankActorComponent::Client_BankExchangeFinished_Implementation(const EBankExchangeResult Result)
{
	OnBankExchangeFinished.Broadcast(Result);
}

void UBankActorComponent::Req_Exchange(const bool bDeposit, const int64 Count)
{
	if (!RobotPlayerComponentUtil::CanPerformGameplayActions(this) || Count <= 0
		|| Count == MIN_int64 || !AuthorizedBankActor.IsValid() || !GetWorld()
		|| AuthorizationExpiresAt <= GetWorld()->GetTimeSeconds())
	{
		FinishExchange(EBankExchangeResult::InvalidRequest);
		return;
	}
	Req_ExchangeOnServer(bDeposit, Count);
}

void UBankActorComponent::Req_ExchangeOnServer_Implementation(const bool bDeposit, const int64 Count)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		|| Count <= 0 || Count == MIN_int64 || !GetWorld()
		|| AuthorizationExpiresAt <= GetWorld()->GetTimeSeconds())
	{
		FinishExchange(EBankExchangeResult::InvalidRequest);
		return;
	}
	AActor* BankActor = AuthorizedBankActor.Get();
	const ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	const APawn* Pawn = PlayerState ? PlayerState->GetPawn() : nullptr;
	if (!IsValid(BankActor) || !Pawn)
	{
		FinishExchange(EBankExchangeResult::Unauthorized);
		return;
	}
	if (FVector::DistSquared(Pawn->GetActorLocation(), BankActor->GetActorLocation())
		> FMath::Square(MaxBankDistance))
	{
		FinishExchange(EBankExchangeResult::TooFar);
		return;
	}
	ExecuteExchange(bDeposit, Count);
}

void UBankActorComponent::ExecuteExchange(const bool bDeposit, const int64 Count)
{
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	UCurrencySubsystem* Currency = GameInstance ? GameInstance->GetSubsystem<UCurrencySubsystem>() : nullptr;
	UInventorySubsystem* InventorySubsystem = GameInstance ? GameInstance->GetSubsystem<UInventorySubsystem>() : nullptr;
	UInventoryComponent* Inventory = RobotPlayerComponentUtil::GetInventoryComponent(this);
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this);
	if (!Currency || !InventorySubsystem || !Inventory || !UserId.IsValid())
	{
		FinishExchange(EBankExchangeResult::SaveFailed);
		return;
	}
	if (!Currency->IsMoneyItem(UItemID::GetMoney()))
	{
		FinishExchange(EBankExchangeResult::InvalidRequest);
		return;
	}
	if (bDeposit && Inventory->Server_GetItemCount(UItemID::GetMoney()) < Count)
	{
		FinishExchange(EBankExchangeResult::InsufficientFunds);
		return;
	}
	if (!bDeposit && !Currency->HasCurrency(UserId, Count))
	{
		FinishExchange(EBankExchangeResult::InsufficientFunds);
		return;
	}

	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	const int64 CurrencyDelta = bDeposit ? Count : -Count;
	const TWeakObjectPtr<UBankActorComponent> WeakThis(this);
	Currency->ApplyCurrencyTransaction(UserId, TransactionId, CurrencyDelta,
		[WeakThis, UserId, TransactionId, Count, bDeposit, InventorySubsystem, CurrencyDelta](const bool bCurrencySaved)
		{
			UBankActorComponent* Component = WeakThis.Get();
			if (!Component || !bCurrencySaved)
			{
				if (Component) Component->FinishExchange(EBankExchangeResult::SaveFailed);
				return;
			}
			FItemData Change;
			Change.ItemId = UItemID::GetMoney();
			Change.Count = bDeposit ? -Count : Count;
			if (!bDeposit)
			{
				Change.Value = InventorySubsystem->GetTotalValue(UItemID::GetMoney());
			}
			TArray<FItemData> Changes;
			Changes.Add(Change);
			InventorySubsystem->ApplyInventoryBatchTransaction(UserId, TransactionId, Changes,
				[WeakThis, UserId, TransactionId, CurrencyDelta](const bool bInventorySaved)
				{
					UBankActorComponent* Current = WeakThis.Get();
					if (!Current)
					{
						return;
					}
					UCurrencySubsystem* CurrencySubsystem = Current->GetWorld()->GetGameInstance()
						->GetSubsystem<UCurrencySubsystem>();
					if (!bInventorySaved)
					{
						CurrencySubsystem->RollbackCurrencyTransaction(UserId, TransactionId, CurrencyDelta,
							[WeakThis](const bool bRolledBack)
							{
								if (UBankActorComponent* Inner = WeakThis.Get())
									Inner->FinishExchange(bRolledBack ? EBankExchangeResult::InventoryRejected : EBankExchangeResult::SaveFailed);
							});
						return;
					}
					CurrencySubsystem->FinalizeCurrencyTransaction(UserId, TransactionId,
						[WeakThis, UserId, TransactionId](const bool bCurrencyFinalized)
						{
							if (!bCurrencyFinalized)
							{
								if (UBankActorComponent* Inner = WeakThis.Get()) Inner->FinishExchange(EBankExchangeResult::SaveFailed);
								return;
							}
							if (UBankActorComponent* Inner = WeakThis.Get())
							{
								if (UInventorySubsystem* Inventory = Inner->GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
								{
									Inventory->FinalizeInventoryTransaction(UserId, TransactionId,
										[WeakThis](const bool bInventoryFinalized)
										{
											if (UBankActorComponent* Component = WeakThis.Get())
												Component->FinishExchange(bInventoryFinalized ? EBankExchangeResult::Success : EBankExchangeResult::SaveFailed);
										});
								}
							}
						});
				});
		});
}

void UBankActorComponent::FinishExchange(const EBankExchangeResult Result)
{
	OnBankExchangeFinished.Broadcast(Result);
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		Client_BankExchangeFinished(Result);
	}
}
