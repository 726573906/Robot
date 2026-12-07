#include "NPCWorldStateComponent.h"

#include "Net/UnrealNetwork.h"
#include "NPCWorldSubsystem.h"

UNPCWorldStateComponent::UNPCWorldStateComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UNPCWorldStateComponent::BeginPlay()
{
	Super::BeginPlay();
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		if (UNPCWorldSubsystem* Subsystem = GetWorld()->GetGameInstance()
			->GetSubsystem<UNPCWorldSubsystem>())
		{
			Subsystem->RegisterNPC(this);
		}
	}
	ApplyActiveState();
}

void UNPCWorldStateComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetOwner() && GetOwner()->HasAuthority() && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UNPCWorldSubsystem* Subsystem = GetWorld()->GetGameInstance()
			->GetSubsystem<UNPCWorldSubsystem>())
		{
			Subsystem->UnregisterNPC(this);
		}
	}
	Super::EndPlay(EndPlayReason);
}

void UNPCWorldStateComponent::GetLifetimeReplicatedProps(
	TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, bActive);
}

bool UNPCWorldStateComponent::Server_SetNPCActive(const bool bNewActive)
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return false;
	bActive = bNewActive;
	ApplyActiveState();
	GetOwner()->ForceNetUpdate();
	return Server_SaveNPCState();
}

bool UNPCWorldStateComponent::Server_SaveNPCState()
{
	UNPCWorldSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UNPCWorldSubsystem>() : nullptr;
	return GetOwner() && GetOwner()->HasAuthority() && Subsystem
		&& Subsystem->SaveNPCState(this);
}

void UNPCWorldStateComponent::Server_ApplySavedState(const FTransform& Transform,
	const bool bNewActive)
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	GetOwner()->SetActorTransform(Transform, false, nullptr, ETeleportType::TeleportPhysics);
	bActive = bNewActive;
	ApplyActiveState();
	GetOwner()->ForceNetUpdate();
}

void UNPCWorldStateComponent::OnRep_Active()
{
	ApplyActiveState();
}

void UNPCWorldStateComponent::ApplyActiveState()
{
	if (AActor* Owner = GetOwner())
	{
		Owner->SetActorHiddenInGame(!bActive);
		Owner->SetActorEnableCollision(bActive);
		Owner->SetActorTickEnabled(bActive);
	}
}
