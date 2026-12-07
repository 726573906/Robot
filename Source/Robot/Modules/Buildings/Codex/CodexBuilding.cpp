#include "CodexBuilding.h"

#include "Components/SceneComponent.h"

UCodexBuildingComponent::UCodexBuildingComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

bool UCodexBuildingComponent::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!FMath::IsFinite(MaxAccessDistance) || MaxAccessDistance < 50.0f || MaxAccessDistance > 1000.0f)
	{
		OutError = TEXT("图鉴工作台最大交互距离必须是 50 到 1000 之间的有限值。");
		return false;
	}
	if (AllowedItemIds.Contains(FString()))
	{
		OutError = TEXT("图鉴道具白名单不能包含空道具 ID；空集合表示允许全部道具。");
		return false;
	}
	return true;
}

bool UCodexBuildingComponent::IsItemAllowed(const FString& ItemId) const
{
	return !ItemId.IsEmpty() && (AllowedItemIds.IsEmpty() || AllowedItemIds.Contains(ItemId));
}

bool UCodexBuildingComponent::Client_IsWithinAccessRange(const APawn* Pawn) const
{
	const ABaseBuilding* Building = Cast<ABaseBuilding>(GetOwner());
	FString ConfigurationError;
	return IsValid(Pawn) && IsValid(Building) && Building->CanInteractWithBuilding()
		&& ValidateConfiguration(ConfigurationError)
		&& FVector::DistSquared(Pawn->GetActorLocation(), Building->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UCodexBuildingComponent::Server_IsWithinAccessRange(const APawn* Pawn) const
{
	return GetOwner() && GetOwner()->HasAuthority() && Client_IsWithinAccessRange(Pawn);
}

ACodexBuilding::ACodexBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	CodexComponent = CreateDefaultSubobject<UCodexBuildingComponent>(TEXT("CodexComponent"));
	CodexComponent->SetIsReplicated(true);
}
