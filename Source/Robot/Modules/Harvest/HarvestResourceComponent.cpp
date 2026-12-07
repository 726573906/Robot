#include "HarvestResourceComponent.h"

#include "HarvestActorComponent.h"
#include "Robot/Core/Player/RobotPlayerState.h"

bool UHarvestResourceComponent::Client_CanInteract(const APawn* Pawn) const
{
	return !ResourceInstanceId.IsEmpty() && !RewardKey.IsEmpty()
		&& IsValid(Pawn) && IsValid(GetOwner())
		&& FVector::DistSquared(Pawn->GetActorLocation(), GetOwner()->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UHarvestResourceComponent::Server_GrantToPlayer(ARobotPlayerState* PlayerState) const
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !PlayerState
		|| !PlayerState->CanPerformGameplayActions() || !Client_CanInteract(PlayerState->GetPawn()))
	{
		return false;
	}
	UHarvestActorComponent* Harvest = PlayerState->GetComponentByClass<UHarvestActorComponent>();
	if (!Harvest) return false;
	return Harvest->Server_GrantHarvestFromSource(RewardKey, GetOwner(), ResourceInstanceId,
		FMath::Clamp(GrantCount, 1, 100));
}
