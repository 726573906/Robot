#include "MonsterAIController.h"

#include "Components/StateTreeAIComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Damage.h"
#include "Perception/AISense_Hearing.h"
#include "Perception/AISense_Sight.h"
#include "Perception/AISenseConfig_Damage.h"
#include "Perception/AISenseConfig_Hearing.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Navigation/PathFollowingComponent.h"
#include "StateTree.h"
#include "MonsterCharacter.h"
#include "MonsterRuntimeComponent.h"

AMonsterAIController::AMonsterAIController(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bAttachToPawn = true;
	MonsterPerceptionComponent = CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("MonsterPerception"));
	SetPerceptionComponent(*MonsterPerceptionComponent);

	SightConfig = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("MonsterSight"));
	SightConfig->DetectionByAffiliation.bDetectEnemies = true;
	SightConfig->DetectionByAffiliation.bDetectFriendlies = true;
	SightConfig->DetectionByAffiliation.bDetectNeutrals = true;
	MonsterPerceptionComponent->ConfigureSense(*SightConfig);
	MonsterPerceptionComponent->SetDominantSense(SightConfig->GetSenseImplementation());

	HearingConfig = CreateDefaultSubobject<UAISenseConfig_Hearing>(TEXT("MonsterHearing"));
	HearingConfig->DetectionByAffiliation.bDetectEnemies = true;
	HearingConfig->DetectionByAffiliation.bDetectFriendlies = true;
	HearingConfig->DetectionByAffiliation.bDetectNeutrals = true;
	MonsterPerceptionComponent->ConfigureSense(*HearingConfig);

	DamageConfig = CreateDefaultSubobject<UAISenseConfig_Damage>(TEXT("MonsterDamageSense"));
	MonsterPerceptionComponent->ConfigureSense(*DamageConfig);

	StateTreeComponent = CreateDefaultSubobject<UStateTreeAIComponent>(TEXT("MonsterStateTree"));
	StateTreeComponent->SetStartLogicAutomatically(false);
	BrainComponent = StateTreeComponent;
}

void AMonsterAIController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	ConfigureFromMonster();
	if (MonsterPerceptionComponent)
	{
		MonsterPerceptionComponent->OnTargetPerceptionUpdated.RemoveAll(this);
		MonsterPerceptionComponent->OnTargetPerceptionUpdated.AddDynamic(this,
			&AMonsterAIController::HandleTargetPerceptionUpdated);
	}
}

void AMonsterAIController::OnUnPossess()
{
	if (MonsterPerceptionComponent) MonsterPerceptionComponent->OnTargetPerceptionUpdated.RemoveAll(this);
	if (StateTreeComponent && StateTreeComponent->IsRunning()) StateTreeComponent->StopLogic(TEXT("Monster unpossessed"));
	Super::OnUnPossess();
}

void AMonsterAIController::OnMoveCompleted(const FAIRequestID RequestID,
	const FPathFollowingResult& Result)
{
	Super::OnMoveCompleted(RequestID, Result);
	if (UMonsterRuntimeComponent* Runtime = GetMonsterRuntime())
	{
		Runtime->Server_NotifyMoveCompleted(RequestID, Result.IsSuccess());
	}
}

UMonsterRuntimeComponent* AMonsterAIController::GetMonsterRuntime() const
{
	const AMonsterCharacter* Monster = Cast<AMonsterCharacter>(GetPawn());
	return Monster ? Monster->GetMonsterRuntime() : nullptr;
}

void AMonsterAIController::StopMonsterLogic(const FString& Reason)
{
	StopMovement();
	if (StateTreeComponent && StateTreeComponent->IsRunning()) StateTreeComponent->StopLogic(Reason);
	if (MonsterPerceptionComponent) MonsterPerceptionComponent->Deactivate();
}

void AMonsterAIController::ConfigureFromMonster()
{
	UMonsterRuntimeComponent* Runtime = GetMonsterRuntime();
	if (!Runtime) return;
	const FMonsterDefinition& Definition = Runtime->GetDefinition();
	SetGenericTeamId(FGenericTeamId(static_cast<uint8>(FMath::Clamp(Definition.AI.TeamId, 0, 254))));
	if (SightConfig)
	{
		SightConfig->SightRadius = FMath::Max(0.0f, Definition.AI.SightRadius);
		SightConfig->LoseSightRadius = FMath::Max(SightConfig->SightRadius, Definition.AI.LoseSightRadius);
		SightConfig->PeripheralVisionAngleDegrees = FMath::Clamp(Definition.AI.PeripheralVisionHalfAngle, 0.0f, 180.0f);
		SightConfig->DetectionByAffiliation.bDetectEnemies = !Definition.AI.HostileTeamIds.IsEmpty()
			|| Definition.AI.bCanTargetOtherMonsters;
		SightConfig->DetectionByAffiliation.bDetectFriendlies = Definition.AI.bCanTargetOtherMonsters;
		SightConfig->DetectionByAffiliation.bDetectNeutrals = Definition.AI.bTargetNeutralPawns
			|| Definition.AI.bTargetNeutralActors || Definition.AI.bCanTargetOtherMonsters;
		MonsterPerceptionComponent->ConfigureSense(*SightConfig);
	}
	if (HearingConfig)
	{
		HearingConfig->HearingRange = FMath::Max(0.0f, Definition.AI.HearingRange);
		HearingConfig->DetectionByAffiliation.bDetectEnemies = !Definition.AI.HostileTeamIds.IsEmpty()
			|| Definition.AI.bCanTargetOtherMonsters;
		HearingConfig->DetectionByAffiliation.bDetectFriendlies = Definition.AI.bCanTargetOtherMonsters;
		HearingConfig->DetectionByAffiliation.bDetectNeutrals = Definition.AI.bTargetNeutralPawns
			|| Definition.AI.bTargetNeutralActors || Definition.AI.bCanTargetOtherMonsters;
		MonsterPerceptionComponent->ConfigureSense(*HearingConfig);
	}
		MonsterPerceptionComponent->RequestStimuliListenerUpdate();

	UStateTree* StateTree = Definition.StateTree.IsNull() ? nullptr : Definition.StateTree.LoadSynchronous();
	if (StateTree && StateTreeComponent)
	{
		StateTreeComponent->SetStateTree(StateTree);
		Runtime->SetStateTreeDriven(true);
		StateTreeComponent->StartLogic();
	}
	else
	{
		Runtime->SetStateTreeDriven(false);
	}
}

void AMonsterAIController::HandleTargetPerceptionUpdated(AActor* Actor, const FAIStimulus Stimulus)
{
	UMonsterRuntimeComponent* Runtime = GetMonsterRuntime();
	if (!Runtime || Runtime->IsDead() || !IsValid(Actor) || Actor == GetPawn()) return;
	const FAISenseID SightId = UAISense::GetSenseID<UAISense_Sight>();
	const FAISenseID HearingId = UAISense::GetSenseID<UAISense_Hearing>();
	const FAISenseID DamageId = UAISense::GetSenseID<UAISense_Damage>();
	if (Stimulus.Type == SightId)
	{
		if (Stimulus.WasSuccessfullySensed()) Runtime->Server_SetTargetActor(Actor, true);
		else Runtime->Server_LoseConfirmedTarget(Actor);
	}
	else if (Stimulus.Type == HearingId || Stimulus.Type == DamageId)
	{
		if (!Stimulus.WasSuccessfullySensed()) return;
		const FVector Location = !Stimulus.StimulusLocation.ContainsNaN()
			? Stimulus.StimulusLocation : Actor->GetActorLocation();
		Runtime->Server_SetInvestigationLocation(Location);
		if (Stimulus.Type == DamageId && Runtime->GetTargetActor() != Actor)
		{
			Runtime->Server_NotifyDamaged(Actor);
		}
	}
}
