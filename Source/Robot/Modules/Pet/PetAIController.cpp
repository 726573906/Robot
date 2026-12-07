#include "PetAIController.h"

#include "NavigationSystem.h"
#include "PetActor.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "TimerManager.h"

void APetAIController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	const APetActor* Pet = Cast<APetActor>(InPawn);
	const float Interval = Pet ? FMath::Max(0.05f, Pet->GetFollowConfig().FollowUpdateInterval) : 0.25f;
	GetWorldTimerManager().SetTimer(FollowTimer, this, &APetAIController::UpdateFollow, Interval, true, Interval);
}

void APetAIController::OnUnPossess()
{
	GetWorldTimerManager().ClearTimer(FollowTimer);
	Super::OnUnPossess();
}

void APetAIController::UpdateFollow()
{
	APetActor* Pet = Cast<APetActor>(GetPawn());
	ARobotPlayerState* PetPlayerState = Pet ? Pet->GetPetOwnerPlayerState() : nullptr;
	APawn* PlayerPawn = PetPlayerState ? PetPlayerState->GetPawn() : nullptr;
	const URobotAbilitySystemComponent* ASC = PetPlayerState ? PetPlayerState->GetRobotAbilitySystemComponent() : nullptr;
	if (!Pet || !PlayerPawn || !ASC
		|| (ASC->DeathState != ERobotDeathState::Alive && ASC->DeathState != ERobotDeathState::Immortal))
	{
		if (Pet) Pet->Destroy();
		return;
	}

	const FPetConfig& Config = Pet->GetFollowConfig();
	const FVector PlayerLocation = PlayerPawn->GetActorLocation();
	const float Distance = FVector::Dist(Pet->GetActorLocation(), PlayerLocation);
	const FVector Right = PlayerPawn->GetActorRightVector();
	const int32 Slot = FMath::Max(0, Pet->GetCoreSlotIndex());
	const float SideSign = Slot == 0 ? 0.0f : (Slot % 2 == 0 ? 1.0f : -1.0f);
	const float SideStep = Slot == 0 ? 0.0f : (1.0f + static_cast<float>((Slot - 1) / 2)) * Config.StopDistance;
	const FVector NearPlayer = PlayerLocation - PlayerPawn->GetActorForwardVector() * Config.SpawnDistance
		+ Right * SideSign * SideStep;
	if (Distance >= Config.TeleportDistance)
	{
		FVector TeleportLocation = NearPlayer;
		if (UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(GetWorld()))
		{
			FNavLocation Projected;
			if (Navigation->ProjectPointToNavigation(NearPlayer, Projected)) TeleportLocation = Projected.Location;
		}
		StopMovement();
		Pet->TeleportTo(TeleportLocation, PlayerPawn->GetActorRotation(), false, true);
		return;
	}

	const bool bPlayerMoving = PlayerPawn->GetVelocity().SizeSquared2D() > FMath::Square(10.0f);
	if (!bPlayerMoving && Distance <= Config.StopDistance)
	{
		StopMovement();
		return;
	}
	if (Distance > Config.FollowDistance)
	{
		MoveToLocation(NearPlayer, Config.AcceptanceRadius, true, true, true, false, nullptr, true);
	}
}
