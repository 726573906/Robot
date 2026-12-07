#include "CurrencyComponent.h"

#include "Net/UnrealNetwork.h"

UCurrencyComponent::UCurrencyComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UCurrencyComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(ThisClass, Currency, COND_OwnerOnly);
}

void UCurrencyComponent::Server_SetCurrency(const int64 NewCurrency)
{
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}
	Currency = FMath::Max<int64>(0, NewCurrency);
	OnCurrencyChanged.Broadcast(Currency);
	GetOwner()->ForceNetUpdate();
}

void UCurrencyComponent::OnRep_Currency()
{
	OnCurrencyChanged.Broadcast(Currency);
}
