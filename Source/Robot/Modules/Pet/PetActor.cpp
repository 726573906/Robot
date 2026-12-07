#include "PetActor.h"

#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "Components/CapsuleComponent.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "PetAIController.h"

APetActor::APetActor()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicateMovement(true);
	AIControllerClass = APetAIController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	GetCapsuleComponent()->SetCollisionResponseToAllChannels(ECR_Overlap);
	GetCapsuleComponent()->SetGenerateOverlapEvents(true);
	SetCanBeDamaged(false);
}

float APetActor::TakeDamage(const float DamageAmount, const FDamageEvent& DamageEvent,
	AController* EventInstigator, AActor* DamageCauser)
{
	return 0.0f;
}

void APetActor::BeginPlay()
{
	Super::BeginPlay();
	SetCanBeDamaged(false);
}

void APetActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, PetId);
	DOREPLIFETIME(ThisClass, OwnerUserId);
	DOREPLIFETIME(ThisClass, OwnerPlayerAccountId);
	DOREPLIFETIME(ThisClass, CoreSlotIndex);
	DOREPLIFETIME(ThisClass, CurrentEventId);
	DOREPLIFETIME(ThisClass, CurrentEventText);
	DOREPLIFETIME(ThisClass, CurrentEventDisplayDuration);
	DOREPLIFETIME(ThisClass, CurrentEventExpireUnixSeconds);
	DOREPLIFETIME(ThisClass, EventSequence);
}

void APetActor::InitializePet(const FString& InPetId, const int32 InCoreSlotIndex,
	const FPetConfig& InConfig, ARobotPlayerState* InPlayerState)
{
	OwnerUserId = InPlayerState && InPlayerState->GetUniqueId().IsValid()
		? RobotPlayerIdentity::MakeKey(InPlayerState->GetUniqueId()) : FString();
	OwnerPlayerAccountId = InPlayerState ? InPlayerState->GetPlayerAccountId() : FString();
	PetId = InPetId;
	CoreSlotIndex = InCoreSlotIndex;
	PetConfig = InConfig;
	PlayerState = InPlayerState;
	SetOwner(InPlayerState);
	SetCanBeDamaged(false);
	if (UCharacterMovementComponent* Movement = GetCharacterMovement())
	{
		Movement->MaxWalkSpeed = PetConfig.MaxWalkSpeed;
	}
	if (APawn* Pawn = InPlayerState ? InPlayerState->GetPawn() : nullptr)
	{
		const int32 Slot = FMath::Max(0, CoreSlotIndex);
		const float SideSign = Slot == 0 ? 0.0f : (Slot % 2 == 0 ? 1.0f : -1.0f);
		const float SideStep = Slot == 0 ? 0.0f
			: (1.0f + static_cast<float>((Slot - 1) / 2)) * PetConfig.StopDistance;
		SetActorLocation(Pawn->GetActorLocation() - Pawn->GetActorForwardVector() * PetConfig.SpawnDistance
			+ Pawn->GetActorRightVector() * SideSign * SideStep);
	}
	ForceNetUpdate();
}

void APetActor::Server_SetEvent(const FName InEventId, const FText& InText,
	const float InDisplayDurationSeconds)
{
	if (!HasAuthority() || InEventId.IsNone() || InText.IsEmpty())
	{
		return;
	}
	CurrentEventId = InEventId;
	CurrentEventText = InText;
	CurrentEventDisplayDuration = FMath::Max(0.1f, InDisplayDurationSeconds);
	CurrentEventExpireUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp()
		+ FMath::Max<int64>(1, FMath::CeilToInt64(CurrentEventDisplayDuration));
	++EventSequence;
	ForceNetUpdate();
	OnPetEventTriggered.Broadcast(CurrentEventId, CurrentEventText, CurrentEventDisplayDuration);
}

void APetActor::OnRep_CurrentEvent()
{
	if (!CurrentEventId.IsNone() && !CurrentEventText.IsEmpty()
		&& FDateTime::UtcNow().ToUnixTimestamp() <= CurrentEventExpireUnixSeconds)
	{
		OnPetEventTriggered.Broadcast(CurrentEventId, CurrentEventText, CurrentEventDisplayDuration);
	}
}

