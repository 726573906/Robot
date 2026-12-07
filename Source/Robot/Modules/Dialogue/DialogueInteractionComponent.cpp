#include "DialogueInteractionComponent.h"

bool UDialogueInteractionComponent::Client_CanStart(const APawn* Pawn) const
{
	return !GroupId.IsNone() && IsValid(Pawn) && IsValid(GetOwner())
		&& FVector::DistSquared(Pawn->GetActorLocation(), GetOwner()->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UDialogueInteractionComponent::Server_CanStart(const APawn* Pawn) const
{
	return GetOwner() && GetOwner()->HasAuthority() && Client_CanStart(Pawn);
}

