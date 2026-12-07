#include "BankNPCInteractionComponent.h"

#include "BankActorComponent.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "GameFramework/Pawn.h"

bool UBankNPCInteractionComponent::Client_CanOpen(const APawn* Pawn) const
{
	return IsValid(Pawn) && IsValid(GetOwner())
		&& FVector::DistSquared(Pawn->GetActorLocation(), GetOwner()->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UBankNPCInteractionComponent::Server_Authorize(ARobotPlayerState* PlayerState) const
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !PlayerState
		|| !PlayerState->CanPerformGameplayActions() || !Client_CanOpen(PlayerState->GetPawn()))
	{
		return false;
	}
	if (UBankActorComponent* Bank = PlayerState->GetComponentByClass<UBankActorComponent>())
	{
		Bank->Server_AuthorizeBankFromSource(GetOwner(), AuthorizationSeconds);
		Bank->Client_BankAuthorized(GetOwner(), AuthorizationSeconds);
		return true;
	}
	return false;
}
