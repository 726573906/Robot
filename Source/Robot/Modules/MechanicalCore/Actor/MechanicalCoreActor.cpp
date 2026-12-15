#include "MechanicalCoreActor.h"

#include "Components/PrimitiveComponent.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/RobotCharacter.h"

AMechanicalCoreActor::AMechanicalCoreActor()
{
	bReplicates = true;
	SetReplicateMovement(true);
}

void AMechanicalCoreActor::InitializeMechanicalCoreActor(const FString& InCoreKey, const int32 InSlotIndex,
	const float InCurrentHealth, const float InMaxHealth, const ECollisionChannel InCollisionChannel)
{
	CoreKey = InCoreKey;
	SlotIndex = InSlotIndex;
	UpdateMechanicalCoreActor(InCurrentHealth, InMaxHealth, InCollisionChannel);
}

void AMechanicalCoreActor::UpdateMechanicalCoreActor(const float InCurrentHealth, const float InMaxHealth,
	const ECollisionChannel InCollisionChannel)
{
	const float PreviousHealth = CurrentHealth;
	MaxHealth = FMath::Max(0.0f, InMaxHealth);
	CurrentHealth = FMath::Clamp(InCurrentHealth, 0.0f, MaxHealth);
	ApplyCollisionSettings(InCollisionChannel);
	if (PreviousHealth > CurrentHealth + UE_KINDA_SMALL_NUMBER)
	{
		BP_OnMechanicalCoreDamaged(PreviousHealth - CurrentHealth, CurrentHealth);
	}
	if (PreviousHealth > UE_KINDA_SMALL_NUMBER && CurrentHealth <= UE_KINDA_SMALL_NUMBER)
	{
		BP_OnMechanicalCoreDepleted();
	}
	BroadcastPresentationState();
	ForceNetUpdate();
}

bool AMechanicalCoreActor::Server_ApplyIncomingDamage(const FGameplayTagContainer& DamageTypes,
	const float Damage, AActor* InstigatorActor)
{
	if (!HasAuthority() || DamageTypes.IsEmpty() || !FMath::IsFinite(Damage) || Damage <= 0.0f)
	{
		return false;
	}
	ARobotCharacter* Character = Cast<ARobotCharacter>(GetOwner());
	URobotAbilitySystemComponent* AbilitySystem = Character
		? Cast<URobotAbilitySystemComponent>(Character->GetAbilitySystemComponent()) : nullptr;
	if (!AbilitySystem)
	{
		return false;
	}
	for (const FGameplayTag& DamageType : DamageTypes)
	{
		AbilitySystem->Server_ApplyDamage(DamageType, Damage, InstigatorActor);
	}
	return true;
}

void AMechanicalCoreActor::OnRep_CoreHealth(const float PreviousHealth)
{
	if (PreviousHealth > CurrentHealth + UE_KINDA_SMALL_NUMBER)
	{
		BP_OnMechanicalCoreDamaged(PreviousHealth - CurrentHealth, CurrentHealth);
	}
	if (PreviousHealth > UE_KINDA_SMALL_NUMBER && CurrentHealth <= UE_KINDA_SMALL_NUMBER)
	{
		BP_OnMechanicalCoreDepleted();
	}
	BroadcastPresentationState();
}

void AMechanicalCoreActor::OnRep_CoreMaxHealth()
{
	BroadcastPresentationState();
}

void AMechanicalCoreActor::BroadcastPresentationState()
{
	EMechanicalCorePresentationState State = EMechanicalCorePresentationState::Normal;
	if (CurrentHealth <= UE_KINDA_SMALL_NUMBER)
	{
		State = EMechanicalCorePresentationState::Damaged;
	}
	else if (CurrentHealth < MaxHealth - UE_KINDA_SMALL_NUMBER)
	{
		State = EMechanicalCorePresentationState::Broken;
	}
	BP_OnMechanicalCoreStateChanged(State, CurrentHealth, MaxHealth);
}

void AMechanicalCoreActor::ApplyCollisionSettings(const ECollisionChannel InCollisionChannel)
{
	TInlineComponentArray<UPrimitiveComponent*> PrimitiveComponents(this);
	GetComponents(PrimitiveComponents);
	for (UPrimitiveComponent* Primitive : PrimitiveComponents)
	{
		if (!Primitive)
		{
			continue;
		}
		Primitive->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Primitive->SetCollisionObjectType(InCollisionChannel);
		Primitive->SetGenerateOverlapEvents(true);
	}
}

void AMechanicalCoreActor::BP_OnMechanicalCoreDamaged_Implementation(float, float)
{
}

void AMechanicalCoreActor::BP_OnMechanicalCoreDepleted_Implementation()
{
}

void AMechanicalCoreActor::BP_OnMechanicalCoreStateChanged_Implementation(
	EMechanicalCorePresentationState, float, float)
{
}

void AMechanicalCoreActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AMechanicalCoreActor, CoreKey);
	DOREPLIFETIME(AMechanicalCoreActor, SlotIndex);
	DOREPLIFETIME(AMechanicalCoreActor, CurrentHealth);
	DOREPLIFETIME(AMechanicalCoreActor, MaxHealth);
}
