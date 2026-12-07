#include "RobotBuffTriggerVolume.h"

#include "AbilitySystemInterface.h"
#include "Components/BoxComponent.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"

ARobotBuffTriggerVolume::ARobotBuffTriggerVolume()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.25f;
	bReplicates = true;
	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("BuffBox"));
	Box->SetCollisionProfileName(TEXT("Trigger"));
	SetRootComponent(Box);
}

void ARobotBuffTriggerVolume::BeginPlay()
{
	Super::BeginPlay();
	if (SourceId.IsNone()) SourceId = GetFName();
	if (HasAuthority())
	{
		Box->OnComponentBeginOverlap.AddDynamic(this, &ARobotBuffTriggerVolume::HandleBeginOverlap);
		Box->OnComponentEndOverlap.AddDynamic(this, &ARobotBuffTriggerVolume::HandleEndOverlap);
	}
	else SetActorTickEnabled(false);
}

void ARobotBuffTriggerVolume::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority())
	{
		for (const TPair<TWeakObjectPtr<URobotAbilitySystemComponent>, FRobotBuffOverlapState>& Pair : Overlaps)
		{
			if (URobotAbilitySystemComponent* ASC = Pair.Key.Get(); ASC && Pair.Value.bApplied)
			{
				ASC->Server_BeginBuffDecay(SourceId, BuffId, FMath::Max(0.1f, ExitLevelDownSeconds));
			}
		}
		Overlaps.Reset();
	}
	Super::EndPlay(EndPlayReason);
}

URobotAbilitySystemComponent* ARobotBuffTriggerVolume::ResolveASC(AActor* Actor) const
{
	const IAbilitySystemInterface* Interface = Cast<IAbilitySystemInterface>(Actor);
	return Interface ? Cast<URobotAbilitySystemComponent>(Interface->GetAbilitySystemComponent()) : nullptr;
}

void ARobotBuffTriggerVolume::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (URobotAbilitySystemComponent* ASC = ResolveASC(OtherActor))
	{
		FRobotBuffOverlapState& State = Overlaps.FindOrAdd(ASC);
		State.ASC = ASC;
		const bool bFirstComponentOverlap = State.OverlapCount <= 0;
		State.OverlapCount = FMath::Max(0, State.OverlapCount) + 1;
		if (bFirstComponentOverlap)
		{
			State.bInside = true;
			State.Elapsed = 0.0f;
		}
	}
}

void ARobotBuffTriggerVolume::HandleEndOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32)
{
	if (URobotAbilitySystemComponent* ASC = ResolveASC(OtherActor))
	{
		if (FRobotBuffOverlapState* State = Overlaps.Find(ASC))
		{
			State->OverlapCount = FMath::Max(0, State->OverlapCount - 1);
			if (State->OverlapCount == 0)
			{
				State->bInside = false;
				State->Elapsed = 0.0f;
			}
		}
	}
}

void ARobotBuffTriggerVolume::Tick(const float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	for (auto It = Overlaps.CreateIterator(); It; ++It)
	{
		FRobotBuffOverlapState& State = It.Value();
		URobotAbilitySystemComponent* ASC = State.ASC.Get();
		if (!ASC)
		{
			It.RemoveCurrent();
			continue;
		}
		if (State.bApplied && !ASC->HasBuffSource(SourceId, BuffId))
		{
			// 死亡会清空 ASC 中的 Buff；盒子需同步清除本地标记，复活后才能重新施加。
			State.bApplied = false;
			State.Elapsed = 0.0f;
		}
		State.Elapsed += DeltaSeconds;
		if (State.bInside)
		{
			if (!State.bApplied && State.Elapsed >= EnterDelaySeconds)
			{
				State.Level = FMath::Max(1, InitialLevel);
				State.bApplied = ASC->Server_SetBuffSource(SourceId, BuffId, State.Level, false);
				State.Elapsed = 0.0f;
			}
		}
		else if (!State.bApplied)
		{
			It.RemoveCurrent();
		}
		else if (State.Elapsed >= ExitDelaySeconds)
		{
			ASC->Server_BeginBuffDecay(SourceId, BuffId, FMath::Max(0.1f, ExitLevelDownSeconds));
			State.bApplied = false;
			State.Elapsed = 0.0f;
			It.RemoveCurrent();
		}
	}
}

