#include "TrapBuilding.h"

#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "CollisionQueryParams.h"
#include "Engine/OverlapResult.h"
#include "GameFramework/DamageType.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "WorldCollision.h"
#include "AbilitySystemInterface.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Modules/Monster/MonsterCharacter.h"

ATrapBuilding::ATrapBuilding()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.05f;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	TriggerVolume = CreateDefaultSubobject<USphereComponent>(TEXT("TriggerVolume"));
	TriggerVolume->SetupAttachment(SceneRoot);
	TriggerVolume->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	TriggerVolume->SetCollisionObjectType(ECC_WorldDynamic);
	TriggerVolume->SetCollisionResponseToAllChannels(ECR_Overlap);
	TriggerVolume->SetGenerateOverlapEvents(true);
	TriggerVolume->SetSphereRadius(150.0f);
}

void ATrapBuilding::SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId,
	const FString& InParentUniqueId, const EBuildingState InState, const int64 InBuildStartTime,
	const int64 InBuildTime, const float InMaxHealth, const float InCurrentHealth)
{
	Super::SetData(InBuildingConfig, InUniqueId, InParentUniqueId, InState, InBuildStartTime,
		InBuildTime, InMaxHealth, InCurrentHealth);

	DamageType = InBuildingConfig.TrapDamageType;
	DamageValue = FMath::Max(0.0f, InBuildingConfig.TrapDamageValue);
	DamageIntervalSeconds = FMath::Max(0.05f, InBuildingConfig.TrapDamageIntervalSeconds);
	TriggerRadius = FMath::Max(1.0f, InBuildingConfig.TrapTriggerRadius);
	RefreshTriggerVolume();
	TargetStates.Reset();
	ForceNetUpdate();
}

void ATrapBuilding::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, DamageType);
	DOREPLIFETIME(ThisClass, DamageValue);
	DOREPLIFETIME(ThisClass, DamageIntervalSeconds);
	DOREPLIFETIME(ThisClass, TriggerRadius);
}

void ATrapBuilding::Tick(const float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (HasAuthority())
	{
		ProcessTrapTargets();
	}
}

bool ATrapBuilding::IsTrapDamageActive() const
{
	return HasAuthority() && CanInteractWithBuilding() && GetCurrentHealth() > 0.0f
		&& DamageType.IsValid() && FMath::IsFinite(DamageValue) && DamageValue > 0.0f
		&& FMath::IsFinite(DamageIntervalSeconds) && DamageIntervalSeconds > 0.0f
		&& FMath::IsFinite(TriggerRadius) && TriggerRadius > 0.0f;
}

void ATrapBuilding::RefreshTriggerVolume()
{
	if (TriggerVolume)
	{
		TriggerVolume->SetSphereRadius(FMath::Max(1.0f, TriggerRadius), true);
	}
}

void ATrapBuilding::ProcessTrapTargets()
{
	if (!IsTrapDamageActive() || !GetWorld())
	{
		TargetStates.Reset();
		return;
	}

	TArray<FOverlapResult> Overlaps;
	FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(TrapDamageOverlap), false, this);
	const FCollisionShape Shape = FCollisionShape::MakeSphere(TriggerRadius);
	GetWorld()->OverlapMultiByObjectType(Overlaps, GetActorLocation(), FQuat::Identity,
		FCollisionObjectQueryParams::AllObjects, Shape, QueryParams);

	TArray<TWeakObjectPtr<AActor>> CurrentTargets;
	CurrentTargets.Reserve(Overlaps.Num());
	for (const FOverlapResult& Overlap : Overlaps)
	{
		AActor* Target = Overlap.GetActor();
		if (!IsValid(Target) || Target == this || CurrentTargets.Contains(TWeakObjectPtr<AActor>(Target)))
		{
			continue;
		}
		CurrentTargets.Add(Target);

		FTrapTargetState* State = TargetStates.FindByPredicate([Target](const FTrapTargetState& Entry)
		{
			return Entry.Target.Get() == Target;
		});
		if (!State)
		{
			FTrapTargetState& NewState = TargetStates.AddDefaulted_GetRef();
			NewState.Target = Target;
			State = &NewState;
		}

		const double Now = GetWorld()->GetTimeSeconds();
		if (Now + static_cast<double>(KINDA_SMALL_NUMBER) < State->NextDamageTime)
		{
			continue;
		}

		const float AppliedDamage = ApplyTrapDamage(Target);
		Multicast_TrapDamageTriggered(Target, AppliedDamage, DamageType);
		State->NextDamageTime = Now + static_cast<double>(DamageIntervalSeconds);
	}

	TargetStates.RemoveAll([&CurrentTargets](const FTrapTargetState& Entry)
	{
		return !Entry.Target.IsValid() || !CurrentTargets.Contains(Entry.Target);
	});
}

float ATrapBuilding::ApplyTrapDamage(AActor* TargetActor)
{
	if (!IsValid(TargetActor) || TargetActor == this || !HasAuthority())
	{
		return 0.0f;
	}

	if (AMonsterCharacter* Monster = Cast<AMonsterCharacter>(TargetActor))
	{
		return Monster->Server_ApplyMonsterDamage(DamageType, DamageValue, this);
	}

	if (IAbilitySystemInterface* AbilityInterface = Cast<IAbilitySystemInterface>(TargetActor))
	{
		if (URobotAbilitySystemComponent* RobotASC = Cast<URobotAbilitySystemComponent>(
			AbilityInterface->GetAbilitySystemComponent()))
		{
			return RobotASC->Server_ApplyDamage(DamageType, DamageValue, this);
		}
	}

	return UGameplayStatics::ApplyDamage(TargetActor, DamageValue, GetInstigatorController(),
		this, UDamageType::StaticClass());
}

void ATrapBuilding::Multicast_TrapDamageTriggered_Implementation(AActor* TargetActor,
	const float AppliedDamage, const FGameplayTag InDamageType)
{
	BP_OnTrapDamageTriggered(TargetActor, AppliedDamage, InDamageType);
}
