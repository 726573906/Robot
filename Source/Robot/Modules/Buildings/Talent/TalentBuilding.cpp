#include "TalentBuilding.h"

#include "Components/SceneComponent.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/TalentTree/TalentTreeComponent.h"
#include "Robot/Modules/TalentTree/TalentTreeSubsystem.h"

UTalentBuildingComponent::UTalentBuildingComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

bool UTalentBuildingComponent::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!FMath::IsFinite(MaxAccessDistance) || MaxAccessDistance < 50.0f || MaxAccessDistance > 1000.0f)
	{
		OutError = TEXT("天赋工作台最大交互距离必须是 50 到 1000 之间的有限值。");
		return false;
	}
	const UTalentTreeSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr;
	if (!Subsystem || !Subsystem->ValidateTalentConfiguration(OutError))
	{
		return false;
	}
	return true;
}

bool UTalentBuildingComponent::Client_IsWithinAccessRange(const APawn* Pawn) const
{
	const ABaseBuilding* Building = Cast<ABaseBuilding>(GetOwner());
	return IsValid(Pawn) && IsValid(Building) && Building->CanInteractWithBuilding()
		&& FVector::DistSquared(Pawn->GetActorLocation(), Building->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

ETalentTreeRequestResult UTalentBuildingComponent::Server_UpgradeTalent(
	ARobotPlayerState* PlayerState, const FGameplayTag Node, const int32 RequestId,
	int32& OutTargetLevel) const
{
	OutTargetLevel = INDEX_NONE;
	FString ConfigurationError;
	if (!GetOwner() || !GetOwner()->HasAuthority() || !PlayerState
		|| !PlayerState->CanPerformGameplayActions()
		|| !Client_IsWithinAccessRange(PlayerState->GetPawn()) || !ValidateConfiguration(ConfigurationError))
	{
		return ETalentTreeRequestResult::ServerRejected;
	}
	UTalentTreeSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr;
	URobotTalentTreeComponent* TalentTree = PlayerState->GetTalentTreeComponent();
	return Subsystem && TalentTree
		? Subsystem->Server_BeginTalentUpgrade(PlayerState->GetUniqueId(), TalentTree,
			Node, RequestId, OutTargetLevel)
		: ETalentTreeRequestResult::NotReady;
}

ATalentBuilding::ATalentBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	TalentComponent = CreateDefaultSubobject<UTalentBuildingComponent>(TEXT("TalentComponent"));
	TalentComponent->SetIsReplicated(true);
}
