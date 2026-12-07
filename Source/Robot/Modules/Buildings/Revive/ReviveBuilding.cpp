#include "ReviveBuilding.h"

#include "Components/SceneComponent.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"

UReviveBuildingComponent::UReviveBuildingComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

bool UReviveBuildingComponent::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (ReviveLocationOffset.ContainsNaN() || ReviveRotationOffset.ContainsNaN())
	{
		OutError = TEXT("复活点相对位置和相对旋转必须是有限值。");
		return false;
	}
	return true;
}

FTransform UReviveBuildingComponent::GetReviveTransform() const
{
	const AActor* OwnerActor = GetOwner();
	if (!OwnerActor)
	{
		return FTransform::Identity;
	}
	return GetReviveTransformForBuildingTransform(OwnerActor->GetActorTransform());
}

FTransform UReviveBuildingComponent::GetReviveTransformForBuildingTransform(const FTransform& BuildingTransform) const
{
	const FQuat WorldRotation = BuildingTransform.GetRotation() * ReviveRotationOffset.Quaternion();
	const FVector WorldLocation = BuildingTransform.TransformPosition(ReviveLocationOffset);
	return FTransform(WorldRotation, WorldLocation, FVector::OneVector);
}

AReviveBuilding::AReviveBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	ReviveComponent = CreateDefaultSubobject<UReviveBuildingComponent>(TEXT("ReviveComponent"));
	ReviveComponent->SetIsReplicated(true);
}

bool AReviveBuilding::FindServerReviveTransform(const UWorld* World, const FVector& ReferenceLocation, FTransform& OutTransform)
{
	OutTransform = FTransform::Identity;
	if (!World || World->GetNetMode() == NM_Client || !World->GetGameInstance())
	{
		return false;
	}
	const UBuildingManagerSubsystem* BuildingManager = World->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>();
	FTransform BuildingTransform = FTransform::Identity;
	TSubclassOf<ABaseBuilding> BuildingClass;
	if (!BuildingManager || !BuildingManager->FindNearestCompletedBuildingTransformByClass(StaticClass(), ReferenceLocation, BuildingTransform, BuildingClass))
	{
		return false;
	}
	const AReviveBuilding* BuildingDefaults = Cast<AReviveBuilding>(BuildingClass->GetDefaultObject());
	FString ConfigurationError;
	if (!BuildingDefaults || !BuildingDefaults->ReviveComponent || !BuildingDefaults->ReviveComponent->ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	OutTransform = BuildingDefaults->ReviveComponent->GetReviveTransformForBuildingTransform(BuildingTransform);
	return !OutTransform.ContainsNaN();
}
