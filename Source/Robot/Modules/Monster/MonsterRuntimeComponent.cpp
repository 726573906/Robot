#include "MonsterRuntimeComponent.h"

#include "AIController.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "Components/StateTreeAIComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GenericTeamAgentInterface.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "MonsterAIController.h"
#include "MonsterAttributeComponent.h"
#include "MonsterCharacter.h"
#include "MonsterTags.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "AbilitySystemInterface.h"

UMonsterRuntimeComponent::UMonsterRuntimeComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.1f;
	SetIsReplicatedByDefault(true);
}

void UMonsterRuntimeComponent::BeginPlay()
{
	Super::BeginPlay();
	if (GetOwner() && GetOwner()->HasAuthority() && !bInitialized)
	{
		AnchorLocation = GetOwner()->GetActorLocation();
		StateEnteredWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	}
}

void UMonsterRuntimeComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(AttackHitTimer);
		GetWorld()->GetTimerManager().ClearTimer(AttackFinishedTimer);
	}
	Super::EndPlay(EndPlayReason);
}

void UMonsterRuntimeComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, AIState);
	DOREPLIFETIME(ThisClass, TargetActor);
	DOREPLIFETIME(ThisClass, bTargetConfirmed);
	DOREPLIFETIME(ThisClass, LastKnownLocation);
	DOREPLIFETIME(ThisClass, bHasLastKnownLocation);
	DOREPLIFETIME(ThisClass, AnchorLocation);
}

void UMonsterRuntimeComponent::Server_Initialize(const FMonsterDefinition& InDefinition,
	const TArray<FVector>& InPatrolPoints, const FVector& InAnchorLocation)
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	Definition = InDefinition;
	PatrolPoints = InPatrolPoints;
	AnchorLocation = InAnchorLocation;
	bInitialized = true;
	AIState = EMonsterAIState::Idle;
	StateEnteredWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	NextDecisionWorldTime = StateEnteredWorldTime;
	Server_SetMovementProfile(MonsterTags::Movement_Idle);
}

void UMonsterRuntimeComponent::SetStateTreeDriven(const bool bInStateTreeDriven)
{
	bStateTreeDriven = bInStateTreeDriven;
}

void UMonsterRuntimeComponent::TickComponent(const float DeltaTime, const ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!GetOwner() || !GetOwner()->HasAuthority() || !bInitialized) return;
	if (IsDead())
	{
		if (AIState != EMonsterAIState::Dead) TransitionTo(EMonsterAIState::Dead);
		return;
	}
	if (!bStateTreeDriven)
	{
		CheckMoveTimeout();
		TickFallbackAI();
	}
}

bool UMonsterRuntimeComponent::Server_SetTargetActor(AActor* NewTarget, const bool bConfirmed)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !IsTargetAlive(NewTarget)
		|| !IsTargetAllowed(NewTarget) || NewTarget == GetOwner())
	{
		return false;
	}
	AActor* OldTarget = TargetActor;
	TargetActor = NewTarget;
	bTargetConfirmed = bConfirmed;
	LastKnownLocation = NewTarget->GetActorLocation();
	bHasLastKnownLocation = true;
	OnTargetChanged.Broadcast(OldTarget, NewTarget);
	GetOwner()->ForceNetUpdate();
	if (bConfirmed)
	{
		SendStateTreeEvent(MonsterTags::Event_TargetAcquired);
		if (!bStateTreeDriven) TransitionTo(EMonsterAIState::Chase);
	}
	return true;
}

void UMonsterRuntimeComponent::Server_ClearTargetData()
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	AActor* OldTarget = TargetActor;
	TargetActor = nullptr;
	bTargetConfirmed = false;
	bHasLastKnownLocation = false;
	LastKnownLocation = FVector::ZeroVector;
	SearchPoints.Reset();
	SearchIndex = 0;
	bSearchInitialized = false;
	OnTargetChanged.Broadcast(OldTarget, nullptr);
	GetOwner()->ForceNetUpdate();
}

void UMonsterRuntimeComponent::Server_LoseConfirmedTarget(AActor* LostTarget)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || LostTarget != TargetActor) return;
	LastKnownLocation = IsValid(TargetActor) ? TargetActor->GetActorLocation() : LastKnownLocation;
	bHasLastKnownLocation = true;
	AActor* OldTarget = TargetActor;
	TargetActor = nullptr;
	bTargetConfirmed = false;
	OnTargetChanged.Broadcast(OldTarget, nullptr);
	SendStateTreeEvent(MonsterTags::Event_TargetLost);
	if (!bStateTreeDriven) TransitionTo(EMonsterAIState::Search);
}

void UMonsterRuntimeComponent::Server_SetInvestigationLocation(const FVector& Location)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || Location.ContainsNaN()) return;
	InvestigationLocation = Location;
	LastKnownLocation = Location;
	bHasLastKnownLocation = true;
	SendStateTreeEvent(MonsterTags::Event_Stimulus);
	if (!bStateTreeDriven && !HasValidTarget()) TransitionTo(EMonsterAIState::Investigate);
}

void UMonsterRuntimeComponent::Server_NotifyDamaged(AActor* InstigatorActor)
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	if (IsTargetAlive(InstigatorActor) && InstigatorActor != GetOwner())
	{
		Server_SetTargetActor(InstigatorActor, true);
	}
	SendStateTreeEvent(MonsterTags::Event_Damaged);
}

void UMonsterRuntimeComponent::Server_HandleDeath()
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	TransitionTo(EMonsterAIState::Dead);
	SendStateTreeEvent(MonsterTags::Event_Died);
}

bool UMonsterRuntimeComponent::Server_SetAIState(const EMonsterAIState NewState)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !bInitialized) return false;
	if (NewState == EMonsterAIState::Dead)
	{
		if (AIState != EMonsterAIState::Dead) TransitionTo(EMonsterAIState::Dead);
		return true;
	}
	if (IsDead()) return false;

	const EMonsterAIState OldState = AIState;
	AIState = NewState;
	StateEnteredWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	if (NewState == EMonsterAIState::Search)
	{
		SearchPoints.Reset();
		SearchIndex = 0;
		bSearchInitialized = false;
	}
	if (OldState != NewState) OnAIStateChanged.Broadcast(OldState, NewState);
	GetOwner()->ForceNetUpdate();
	return true;
}

void UMonsterRuntimeComponent::Server_NotifyMoveCompleted(const FAIRequestID RequestId,
	const bool bSucceeded)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || bStateTreeDriven || !bMovePending) return;
	if (MoveRequestId.IsValid() && RequestId.IsValid() && !MoveRequestId.IsEquivalent(RequestId)) return;
	bMovePending = false;
	if (!bSucceeded)
	{
		HandleMoveFailure();
		return;
	}
	MoveRetryCount = 0;
	LastMoveActor.Reset();
	switch (AIState)
	{
	case EMonsterAIState::Patrol:
		TransitionTo(EMonsterAIState::Idle);
		break;
	case EMonsterAIState::Search:
		++SearchIndex;
		break;
	case EMonsterAIState::LeashReturn:
		TransitionTo(PatrolPoints.IsEmpty() ? EMonsterAIState::Idle : EMonsterAIState::Patrol);
		break;
	case EMonsterAIState::FlankStrafe:
		TransitionTo(EMonsterAIState::Chase);
		break;
	default:
		break;
	}
}

bool UMonsterRuntimeComponent::Server_FindNextPatrolPoint(FVector& OutPoint)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || PatrolPoints.IsEmpty()) return false;
	PatrolIndex = (PatrolIndex + 1) % PatrolPoints.Num();
	OutPoint = PatrolPoints[PatrolIndex];
	CurrentMoveGoal = OutPoint;
	return !OutPoint.ContainsNaN();
}

void UMonsterRuntimeComponent::Server_ApplySearchPoints(const TArray<FVector>& InSearchPoints)
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	SearchPoints.Reset();
	for (const FVector& Point : InSearchPoints)
	{
		if (!Point.ContainsNaN()) SearchPoints.Add(Point);
	}
	SearchIndex = 0;
	bSearchInitialized = true;
}

bool UMonsterRuntimeComponent::Server_SelectSearchPoint(const bool bAdvanceBeforeSelect,
	FVector& OutPoint)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !bSearchInitialized) return false;
	if (bAdvanceBeforeSelect) ++SearchIndex;
	if (!SearchPoints.IsValidIndex(SearchIndex)) return false;
	OutPoint = SearchPoints[SearchIndex];
	return !OutPoint.ContainsNaN();
}

bool UMonsterRuntimeComponent::Server_SetMovementProfile(const FGameplayTag ProfileTag)
{
	AMonsterCharacter* Monster = GetMonsterOwner();
	if (!Monster || !Monster->HasAuthority() || !ProfileTag.IsValid()) return false;
	for (const FMonsterMovementProfile& Profile : Definition.AI.MovementProfiles)
	{
		if (Profile.ProfileTag == ProfileTag && FMath::IsFinite(Profile.MaxWalkSpeed))
		{
			Monster->GetCharacterMovement()->MaxWalkSpeed = FMath::Max(0.0f, Profile.MaxWalkSpeed);
			return true;
		}
	}
	return false;
}

bool UMonsterRuntimeComponent::Server_StartSingleAttack()
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || bAttackInProgress || !HasValidTarget()
		|| !IsInAttackRange() || !GetWorld()) return false;
	const float Now = GetWorld()->GetTimeSeconds();
	if (Now + UE_KINDA_SMALL_NUMBER < NextAttackAllowedWorldTime) return false;
	bAttackInProgress = true;
	bAttackHitApplied = false;
	const float Windup = FMath::Max(0.0f, Definition.Combat.AttackWindup);
	const float Recovery = FMath::Max(0.0f, Definition.Combat.AttackRecovery);
	NextAttackAllowedWorldTime = Now + FMath::Max(Definition.Combat.AttackCooldown, Windup + Recovery);
	if (AMonsterCharacter* Monster = GetMonsterOwner()) Monster->Server_BeginAttackPresentation();
	SendStateTreeEvent(Definition.Combat.AttackEventTag.IsValid()
		? Definition.Combat.AttackEventTag : MonsterTags::Event_Attack);
	if (Windup <= UE_KINDA_SMALL_NUMBER) PerformAttackHit();
	else GetWorld()->GetTimerManager().SetTimer(AttackHitTimer, this,
		&UMonsterRuntimeComponent::PerformAttackHit, Windup, false);
	const float TotalDuration = FMath::Max(UE_KINDA_SMALL_NUMBER, Windup + Recovery);
	GetWorld()->GetTimerManager().SetTimer(AttackFinishedTimer, this,
		&UMonsterRuntimeComponent::FinishAttack, TotalDuration, false);
	return true;
}

bool UMonsterRuntimeComponent::PlayMontage(UAnimMontage* Montage)
{
	if (AMonsterCharacter* Monster = GetMonsterOwner()) return Monster->Server_PlayPresentationMontage(Montage);
	return false;
}

bool UMonsterRuntimeComponent::IsMontagePlaying(UAnimMontage* Montage) const
{
	const AMonsterCharacter* Monster = GetMonsterOwner();
	const UAnimInstance* AnimInstance = Monster && Monster->GetMesh() ? Monster->GetMesh()->GetAnimInstance() : nullptr;
	return AnimInstance && AnimInstance->Montage_IsPlaying(Montage);
}

bool UMonsterRuntimeComponent::HasValidTarget() const
{
	return bTargetConfirmed && IsTargetAlive(TargetActor);
}

bool UMonsterRuntimeComponent::IsInAttackRange() const
{
	if (!HasValidTarget() || !GetOwner()) return false;
	const float DistanceSquared = FVector::DistSquared(GetOwner()->GetActorLocation(), TargetActor->GetActorLocation());
	const float Range = FMath::Max(0.0f, Definition.AI.AttackRange);
	const bool bCooldownReady = !GetWorld() || GetWorld()->GetTimeSeconds() + UE_KINDA_SMALL_NUMBER >= NextAttackAllowedWorldTime;
	return DistanceSquared <= FMath::Square(Range) && bCooldownReady;
}

bool UMonsterRuntimeComponent::IsBeyondLeash() const
{
	if (!GetOwner()) return false;
	return FVector::DistSquared(GetOwner()->GetActorLocation(), AnchorLocation)
		> FMath::Square(FMath::Max(0.0f, Definition.AI.LeashRadius));
}

bool UMonsterRuntimeComponent::IsDead() const
{
	const AMonsterCharacter* Monster = GetMonsterOwner();
	const UMonsterAttributeComponent* Attributes = Monster ? Monster->GetMonsterAttributes() : nullptr;
	return !Monster || (Attributes && Attributes->IsDead());
}

bool UMonsterRuntimeComponent::IsSearchFinished() const
{
	return (bSearchInitialized && SearchIndex >= SearchPoints.Num())
		|| GetStateElapsedSeconds() >= Definition.AI.SearchTimeout;
}

bool UMonsterRuntimeComponent::IsInvestigateTimedOut() const
{
	return GetStateElapsedSeconds() >= Definition.AI.InvestigateTimeout;
}

float UMonsterRuntimeComponent::GetStateElapsedSeconds() const
{
	return GetWorld() ? FMath::Max(0.0f, GetWorld()->GetTimeSeconds() - StateEnteredWorldTime) : 0.0f;
}

AMonsterCharacter* UMonsterRuntimeComponent::GetMonsterOwner() const
{
	return Cast<AMonsterCharacter>(GetOwner());
}

AMonsterAIController* UMonsterRuntimeComponent::GetMonsterController() const
{
	const AMonsterCharacter* Monster = GetMonsterOwner();
	return Monster ? Cast<AMonsterAIController>(Monster->GetController()) : nullptr;
}

void UMonsterRuntimeComponent::TickFallbackAI()
{
	if (!GetWorld() || GetWorld()->GetTimeSeconds() < NextDecisionWorldTime) return;
	NextDecisionWorldTime = GetWorld()->GetTimeSeconds() + FMath::Max(0.05f, Definition.AI.DecisionInterval);

	if (AIState != EMonsterAIState::Idle && AIState != EMonsterAIState::Patrol
		&& AIState != EMonsterAIState::Investigate && AIState != EMonsterAIState::LeashReturn
		&& AIState != EMonsterAIState::Dead && IsBeyondLeash())
	{
		TransitionTo(EMonsterAIState::LeashReturn);
		return;
	}

	switch (AIState)
	{
	case EMonsterAIState::Idle:
		if (HasValidTarget()) TransitionTo(EMonsterAIState::Chase);
		else if (!PatrolPoints.IsEmpty() && GetStateElapsedSeconds() >= Definition.AI.PatrolWaitSeconds)
			TransitionTo(EMonsterAIState::Patrol);
		break;
	case EMonsterAIState::Patrol:
		if (HasValidTarget()) TransitionTo(EMonsterAIState::Chase);
		else if (PatrolPoints.IsEmpty()) TransitionTo(EMonsterAIState::Idle);
		else if (HasReached(CurrentMoveGoal, Definition.AI.PatrolAcceptanceRadius))
			TransitionTo(EMonsterAIState::Idle);
		break;
	case EMonsterAIState::Investigate:
		if (HasValidTarget()) TransitionTo(EMonsterAIState::Chase);
		else if (IsInvestigateTimedOut()) TransitionTo(PatrolPoints.IsEmpty() ? EMonsterAIState::Idle : EMonsterAIState::Patrol);
		else if (!HasReached(InvestigationLocation, Definition.AI.CombatAcceptanceRadius))
			RequestMoveToLocation(InvestigationLocation, Definition.AI.CombatAcceptanceRadius);
		break;
	case EMonsterAIState::Chase:
		if (!HasValidTarget()) TransitionTo(bHasLastKnownLocation ? EMonsterAIState::Search : EMonsterAIState::LeashReturn);
		else
		{
			LastKnownLocation = TargetActor->GetActorLocation();
			bHasLastKnownLocation = true;
			if (IsInAttackRange()) TransitionTo(EMonsterAIState::Attack);
			else if (Definition.AI.bEnableFlankStrafe && FMath::FRand() <= Definition.AI.FlankChance
				&& BuildFlankPoint(FlankLocation)) TransitionTo(EMonsterAIState::FlankStrafe);
			else RequestMoveToActor(TargetActor, Definition.AI.CombatAcceptanceRadius);
		}
		break;
	case EMonsterAIState::Attack:
		if (!bAttackInProgress) TransitionTo(HasValidTarget() ? EMonsterAIState::Chase : EMonsterAIState::Search);
		break;
	case EMonsterAIState::Search:
		if (HasValidTarget()) TransitionTo(EMonsterAIState::Chase);
		else if (IsSearchFinished()) TransitionTo(EMonsterAIState::LeashReturn);
		else if (SearchPoints.IsValidIndex(SearchIndex))
		{
			if (HasReached(SearchPoints[SearchIndex], Definition.AI.CombatAcceptanceRadius)) ++SearchIndex;
			else RequestMoveToLocation(SearchPoints[SearchIndex], Definition.AI.CombatAcceptanceRadius);
		}
		break;
	case EMonsterAIState::LeashReturn:
		if (HasReached(AnchorLocation, Definition.AI.PatrolAcceptanceRadius))
			TransitionTo(PatrolPoints.IsEmpty() ? EMonsterAIState::Idle : EMonsterAIState::Patrol);
		else RequestMoveToLocation(AnchorLocation, Definition.AI.PatrolAcceptanceRadius);
		break;
	case EMonsterAIState::FlankStrafe:
		if (!HasValidTarget()) TransitionTo(EMonsterAIState::Search);
		else if (IsInAttackRange()) TransitionTo(EMonsterAIState::Attack);
		else if (HasReached(FlankLocation, Definition.AI.CombatAcceptanceRadius)) TransitionTo(EMonsterAIState::Chase);
		else RequestMoveToLocation(FlankLocation, Definition.AI.CombatAcceptanceRadius);
		break;
	case EMonsterAIState::Dead:
	default:
		break;
	}
}

void UMonsterRuntimeComponent::TransitionTo(const EMonsterAIState NewState)
{
	if (AIState == NewState) return;
	ClearMoveTracking();
	if (AMonsterAIController* Controller = GetMonsterController()) Controller->StopMovement();
	const EMonsterAIState OldState = AIState;
	AIState = NewState;
	StateEnteredWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	OnAIStateChanged.Broadcast(OldState, NewState);
	OnEnterState(NewState);
	if (GetOwner()) GetOwner()->ForceNetUpdate();
}

void UMonsterRuntimeComponent::OnEnterState(const EMonsterAIState NewState)
{
	switch (NewState)
	{
	case EMonsterAIState::Idle:
		if (AMonsterAIController* Controller = GetMonsterController()) Controller->StopMovement();
		Server_SetMovementProfile(MonsterTags::Movement_Idle);
		break;
	case EMonsterAIState::Patrol:
		Server_SetMovementProfile(MonsterTags::Movement_Patrol);
		if (Server_FindNextPatrolPoint(CurrentMoveGoal))
			RequestMoveToLocation(CurrentMoveGoal, Definition.AI.PatrolAcceptanceRadius);
		break;
	case EMonsterAIState::Investigate:
		Server_SetMovementProfile(MonsterTags::Movement_Patrol);
		RequestMoveToLocation(InvestigationLocation, Definition.AI.CombatAcceptanceRadius);
		break;
	case EMonsterAIState::Chase:
		Server_SetMovementProfile(MonsterTags::Movement_Chase);
		break;
	case EMonsterAIState::Attack:
		if (AMonsterAIController* Controller = GetMonsterController()) Controller->StopMovement();
		Server_StartSingleAttack();
		break;
	case EMonsterAIState::Search:
		Server_SetMovementProfile(MonsterTags::Movement_Patrol);
		BuildSearchPoints();
		break;
	case EMonsterAIState::LeashReturn:
		Server_ClearTargetData();
		Server_SetMovementProfile(MonsterTags::Movement_Return);
		RequestMoveToLocation(AnchorLocation, Definition.AI.PatrolAcceptanceRadius);
		break;
	case EMonsterAIState::FlankStrafe:
		Server_SetMovementProfile(MonsterTags::Movement_Chase);
		RequestMoveToLocation(FlankLocation, Definition.AI.CombatAcceptanceRadius);
		break;
	case EMonsterAIState::Dead:
		if (GetWorld())
		{
			GetWorld()->GetTimerManager().ClearTimer(AttackHitTimer);
			GetWorld()->GetTimerManager().ClearTimer(AttackFinishedTimer);
		}
		bAttackInProgress = false;
		if (!bStateTreeDriven)
		{
			if (AMonsterAIController* Controller = GetMonsterController()) Controller->StopMonsterLogic(TEXT("Monster died"));
		}
		break;
	}
}

bool UMonsterRuntimeComponent::RequestMoveToLocation(const FVector& Location, const float AcceptanceRadius)
{
	AMonsterAIController* Controller = GetMonsterController();
	if (!Controller || Location.ContainsNaN() || !GetWorld()) return false;
	if (bMovePending && !LastMoveActor.IsValid()
		&& FVector::DistSquared(LastMoveLocation, Location) <= 1.0f)
	{
		return true;
	}
	bMovePending = true;
	LastMoveActor.Reset();
	LastMoveLocation = Location;
	LastMoveAcceptanceRadius = FMath::Max(1.0f, AcceptanceRadius);
	MoveProgressWorldTime = GetWorld()->GetTimeSeconds();
	MoveProgressLocation = GetOwner()->GetActorLocation();
	const EPathFollowingRequestResult::Type Result = Controller->MoveToLocation(Location,
		LastMoveAcceptanceRadius, true, true, true, false);
	MoveRequestId = Controller->GetCurrentMoveRequestID();
	if (Result == EPathFollowingRequestResult::AlreadyAtGoal) Server_NotifyMoveCompleted(MoveRequestId, true);
	else if (Result == EPathFollowingRequestResult::Failed) Server_NotifyMoveCompleted(MoveRequestId, false);
	return Result != EPathFollowingRequestResult::Failed;
}

bool UMonsterRuntimeComponent::RequestMoveToActor(AActor* Actor, const float AcceptanceRadius)
{
	AMonsterAIController* Controller = GetMonsterController();
	if (!Controller || !IsValid(Actor) || !GetWorld()) return false;
	if (bMovePending && LastMoveActor.Get() == Actor) return true;
	bMovePending = true;
	LastMoveActor = Actor;
	LastMoveLocation = Actor->GetActorLocation();
	LastMoveAcceptanceRadius = FMath::Max(1.0f, AcceptanceRadius);
	MoveProgressWorldTime = GetWorld()->GetTimeSeconds();
	MoveProgressLocation = GetOwner()->GetActorLocation();
	const EPathFollowingRequestResult::Type Result = Controller->MoveToActor(Actor,
		LastMoveAcceptanceRadius, true, true, true, nullptr, true);
	MoveRequestId = Controller->GetCurrentMoveRequestID();
	if (Result == EPathFollowingRequestResult::AlreadyAtGoal) Server_NotifyMoveCompleted(MoveRequestId, true);
	else if (Result == EPathFollowingRequestResult::Failed) Server_NotifyMoveCompleted(MoveRequestId, false);
	return Result != EPathFollowingRequestResult::Failed;
}

void UMonsterRuntimeComponent::CheckMoveTimeout()
{
	if (!bMovePending || !GetWorld() || !GetOwner()) return;
	const float Now = GetWorld()->GetTimeSeconds();
	if (FVector::DistSquared2D(MoveProgressLocation, GetOwner()->GetActorLocation()) >= FMath::Square(25.0f))
	{
		MoveProgressLocation = GetOwner()->GetActorLocation();
		MoveProgressWorldTime = Now;
		return;
	}
	if (Now - MoveProgressWorldTime < Definition.AI.MoveFailureTimeout)
	{
		return;
	}
	bMovePending = false;
	if (AMonsterAIController* Controller = GetMonsterController()) Controller->StopMovement();
	HandleMoveFailure();
}

void UMonsterRuntimeComponent::HandleMoveFailure()
{
	++MoveRetryCount;
	if (MoveRetryCount <= Definition.AI.MaxMoveRetries)
	{
		if (AActor* Actor = LastMoveActor.Get()) RequestMoveToActor(Actor, LastMoveAcceptanceRadius);
		else RequestMoveToLocation(LastMoveLocation, LastMoveAcceptanceRadius);
		return;
	}
	MoveRetryCount = 0;
	LastMoveActor.Reset();
	switch (AIState)
	{
	case EMonsterAIState::Patrol:
		TransitionTo(EMonsterAIState::Idle);
		break;
	case EMonsterAIState::Investigate:
		TransitionTo(PatrolPoints.IsEmpty() ? EMonsterAIState::Idle : EMonsterAIState::Patrol);
		break;
	case EMonsterAIState::Chase:
		TransitionTo(EMonsterAIState::Search);
		break;
	case EMonsterAIState::Search:
		++SearchIndex;
		break;
	case EMonsterAIState::LeashReturn:
		if (Definition.AI.bTeleportToAnchorAfterLeashFailure && GetOwner())
		{
			GetOwner()->SetActorLocation(AnchorLocation, false, nullptr, ETeleportType::TeleportPhysics);
		}
		TransitionTo(PatrolPoints.IsEmpty() ? EMonsterAIState::Idle : EMonsterAIState::Patrol);
		break;
	case EMonsterAIState::FlankStrafe:
		TransitionTo(EMonsterAIState::Chase);
		break;
	default:
		break;
	}
}

void UMonsterRuntimeComponent::ClearMoveTracking()
{
	bMovePending = false;
	MoveRetryCount = 0;
	MoveProgressWorldTime = 0.0f;
	MoveRequestId = FAIRequestID::InvalidRequest;
	LastMoveAcceptanceRadius = 0.0f;
	MoveProgressLocation = FVector::ZeroVector;
	LastMoveActor.Reset();
}

bool UMonsterRuntimeComponent::HasReached(const FVector& Location, const float AcceptanceRadius) const
{
	return GetOwner() && FVector::DistSquared2D(GetOwner()->GetActorLocation(), Location)
		<= FMath::Square(FMath::Max(1.0f, AcceptanceRadius));
}

void UMonsterRuntimeComponent::BuildSearchPoints()
{
	SearchPoints.Reset();
	SearchIndex = 0;
	bSearchInitialized = true;
	if (bHasLastKnownLocation) SearchPoints.Add(LastKnownLocation);
	UNavigationSystemV1* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!Navigation) return;
	const int32 Count = FMath::Max(0, Definition.AI.SearchPointCount);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FNavLocation Result;
		if (Navigation->GetRandomReachablePointInRadius(
			bHasLastKnownLocation ? LastKnownLocation : GetOwner()->GetActorLocation(),
			FMath::Max(1.0f, Definition.AI.SearchRadius), Result))
		{
			SearchPoints.Add(Result.Location);
		}
	}
}

bool UMonsterRuntimeComponent::BuildFlankPoint(FVector& OutPoint) const
{
	if (!HasValidTarget()) return false;
	UNavigationSystemV1* Navigation = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!Navigation) return false;
	FNavLocation Result;
	if (!Navigation->GetRandomReachablePointInRadius(TargetActor->GetActorLocation(),
		FMath::Max(1.0f, Definition.AI.FlankRadius), Result)) return false;
	OutPoint = Result.Location;
	return true;
}

void UMonsterRuntimeComponent::PerformAttackHit()
{
	if (!bAttackInProgress || bAttackHitApplied || IsDead()) return;
	bAttackHitApplied = true;
	if (!HasValidTarget() || !GetOwner()
		|| FVector::DistSquared(GetOwner()->GetActorLocation(), TargetActor->GetActorLocation())
		> FMath::Square(FMath::Max(0.0f, Definition.AI.AttackRange)))
	{
		return;
	}
	if (AMonsterCharacter* Monster = GetMonsterOwner()) Monster->Server_ApplyAttackToTarget(TargetActor);
}

void UMonsterRuntimeComponent::FinishAttack()
{
	bAttackInProgress = false;
	SendStateTreeEvent(MonsterTags::Event_AttackFinished);
}

void UMonsterRuntimeComponent::SendStateTreeEvent(const FGameplayTag EventTag) const
{
	if (!EventTag.IsValid()) return;
	if (const AMonsterAIController* Controller = GetMonsterController())
	{
		if (UStateTreeAIComponent* StateTree = Controller->GetStateTreeComponent())
		{
			StateTree->SendStateTreeEvent(EventTag);
		}
	}
}

bool UMonsterRuntimeComponent::IsTargetAllowed(AActor* Actor) const
{
	if (!IsValid(Actor) || Actor == GetOwner()) return false;
	if (const AMonsterCharacter* OtherMonster = Cast<AMonsterCharacter>(Actor))
	{
		if (!Definition.AI.bCanTargetOtherMonsters) return false;
		const AMonsterCharacter* SelfMonster = GetMonsterOwner();
		if (!SelfMonster || SelfMonster->GetGenericTeamId().GetId()
			== OtherMonster->GetGenericTeamId().GetId()) return false;
		return Definition.AI.HostileTeamIds.IsEmpty()
			|| SelfMonster->GetTeamAttitudeTowards(*Actor) == ETeamAttitude::Hostile;
	}

	const IGenericTeamAgentInterface* OtherTeam = Cast<const IGenericTeamAgentInterface>(Actor);
	if (OtherTeam && OtherTeam->GetGenericTeamId().GetId() != FGenericTeamId::NoTeam.GetId())
	{
		const AMonsterCharacter* SelfMonster = GetMonsterOwner();
		if (SelfMonster && SelfMonster->GetTeamAttitudeTowards(*Actor) == ETeamAttitude::Hostile)
		{
			return true;
		}
		return false;
	}
	return Actor->IsA<APawn>() ? Definition.AI.bTargetNeutralPawns : Definition.AI.bTargetNeutralActors;
}

bool UMonsterRuntimeComponent::IsTargetAlive(AActor* Actor) const
{
	if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) return false;
	if (const AMonsterCharacter* Monster = Cast<AMonsterCharacter>(Actor))
	{
		return Monster->GetMonsterAttributes() && !Monster->GetMonsterAttributes()->IsDead();
	}
	if (const IAbilitySystemInterface* Interface = Cast<IAbilitySystemInterface>(Actor))
	{
		if (const URobotAbilitySystemComponent* ASC = Cast<URobotAbilitySystemComponent>(Interface->GetAbilitySystemComponent()))
		{
			return ASC->DeathState != ERobotDeathState::Death && ASC->DeathState != ERobotDeathState::DBNO;
		}
	}
	return true;
}

void UMonsterRuntimeComponent::OnRep_AIState(const EMonsterAIState OldState)
{
	OnAIStateChanged.Broadcast(OldState, AIState);
}

void UMonsterRuntimeComponent::OnRep_TargetActor(AActor* OldTarget)
{
	OnTargetChanged.Broadcast(OldTarget, TargetActor);
}
