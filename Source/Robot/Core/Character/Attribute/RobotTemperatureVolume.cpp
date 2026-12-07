#include "RobotTemperatureVolume.h"

#include "AbilitySystemInterface.h"
#include "Components/BoxComponent.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Tags/RobotAttributeSystemTags.h"

ARobotTemperatureVolume::ARobotTemperatureVolume()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("TemperatureBox"));
	Box->SetCollisionProfileName(TEXT("Trigger"));
	SetRootComponent(Box);
	Mode = RobotAttributeSystemTags::TemperatureVolume_Fixed;
}

void ARobotTemperatureVolume::BeginPlay()
{
	Super::BeginPlay();
	if (SourceId.IsNone()) SourceId = GetFName();
	if (HasAuthority())
	{
		Box->OnComponentBeginOverlap.AddDynamic(this, &ARobotTemperatureVolume::HandleBeginOverlap);
		Box->OnComponentEndOverlap.AddDynamic(this, &ARobotTemperatureVolume::HandleEndOverlap);
	}
}

void ARobotTemperatureVolume::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority())
	{
		for (const TPair<TWeakObjectPtr<URobotAbilitySystemComponent>, int32>& Pair : OverlappingAbilitySystems)
		{
			if (URobotAbilitySystemComponent* ASC = Pair.Key.Get()) ASC->Server_LeaveTemperatureSource(SourceId);
		}
		OverlappingAbilitySystems.Reset();
	}
	Super::EndPlay(EndPlayReason);
}

URobotAbilitySystemComponent* ARobotTemperatureVolume::ResolveASC(AActor* Actor) const
{
	const IAbilitySystemInterface* Interface = Cast<IAbilitySystemInterface>(Actor);
	return Interface ? Cast<URobotAbilitySystemComponent>(Interface->GetAbilitySystemComponent()) : nullptr;
}

void ARobotTemperatureVolume::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (URobotAbilitySystemComponent* ASC = ResolveASC(OtherActor))
	{
		int32& OverlapCount = OverlappingAbilitySystems.FindOrAdd(ASC);
		++OverlapCount;
		if (OverlapCount > 1) return;
		FRobotTemperatureSourceState State;
		State.SourceId = SourceId;
		State.Mode = Mode;
		State.Priority = Priority;
		State.FixedTemperature = FixedTemperature;
		State.LevelTemperatures = LevelTemperatures;
		State.ExitReturnRatePerSecond = ExitReturnRatePerSecond;
		ASC->Server_EnterTemperatureSource(State);
	}
}

void ARobotTemperatureVolume::HandleEndOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32)
{
	if (URobotAbilitySystemComponent* ASC = ResolveASC(OtherActor))
	{
		if (int32* OverlapCount = OverlappingAbilitySystems.Find(ASC))
		{
			*OverlapCount = FMath::Max(0, *OverlapCount - 1);
			if (*OverlapCount == 0)
			{
				OverlappingAbilitySystems.Remove(ASC);
				ASC->Server_LeaveTemperatureSource(SourceId);
			}
		}
	}
}

