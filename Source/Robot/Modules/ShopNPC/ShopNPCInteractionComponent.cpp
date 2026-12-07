#include "ShopNPCInteractionComponent.h"

#include "Robot/Core/Player/RobotPlayerState.h"
#include "ShopActorComponent.h"

bool UShopNPCInteractionComponent::Client_CanOpen(const APawn* Pawn) const
{
	return !NPCId.IsNone() && IsValid(Pawn) && IsValid(GetOwner())
		&& FVector::DistSquared(Pawn->GetActorLocation(), GetOwner()->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UShopNPCInteractionComponent::Server_Authorize(ARobotPlayerState* PlayerState) const
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !PlayerState
		|| !PlayerState->CanPerformGameplayActions() || !Client_CanOpen(PlayerState->GetPawn()))
	{
		return false;
	}
	TInlineComponentArray<UShopActorComponent*> ShopComponents(PlayerState);
	for (UShopActorComponent* Shop : ShopComponents)
	{
		if (Shop && Shop->MatchesNPCId(NPCId))
		{
			Shop->Server_AuthorizeShopPurchaseFromSource(GetOwner(), AuthorizationSeconds);
			Shop->Client_ShopAuthorized(GetOwner(), AuthorizationSeconds);
			return true;
		}
	}
	return false;
}
