#include "TaskNPCInteractionComponent.h"

#include "Robot/Core/Player/RobotPlayerState.h"

bool UTaskNPCInteractionComponent::Server_CanInteract(const ARobotPlayerState* PlayerState) const
{
	const AActor* OwnerActor = GetOwner();
	const APawn* Pawn = PlayerState ? PlayerState->GetPawn() : nullptr;
	return OwnerActor && OwnerActor->HasAuthority() && Pawn && !NPCId.IsNone()
		&& FVector::DistSquared(OwnerActor->GetActorLocation(), Pawn->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}
