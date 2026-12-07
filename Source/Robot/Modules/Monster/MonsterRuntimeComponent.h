#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AITypes.h"
#include "MonsterTypes.h"
#include "MonsterRuntimeComponent.generated.h"

class AMonsterAIController;
class AMonsterCharacter;
class UAnimMontage;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMonsterAIStateChanged, EMonsterAIState, OldState,
	EMonsterAIState, NewState);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMonsterTargetChanged, AActor*, OldTarget, AActor*, NewTarget);

UCLASS(ClassGroup=(Monster), meta=(BlueprintSpawnableComponent))
class ROBOT_API UMonsterRuntimeComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UMonsterRuntimeComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType,
		FActorComponentTickFunction* ThisTickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void Server_Initialize(const FMonsterDefinition& InDefinition, const TArray<FVector>& InPatrolPoints,
		const FVector& InAnchorLocation);
	void SetStateTreeDriven(bool bInStateTreeDriven);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|AI")
	bool Server_SetTargetActor(AActor* NewTarget, bool bConfirmed = true);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|AI")
	void Server_ClearTargetData();

	void Server_LoseConfirmedTarget(AActor* LostTarget);
	void Server_SetInvestigationLocation(const FVector& Location);
	void Server_NotifyDamaged(AActor* InstigatorActor);
	void Server_HandleDeath();
	void Server_NotifyMoveCompleted(FAIRequestID RequestId, bool bSucceeded);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|AI")
	bool Server_SetAIState(EMonsterAIState NewState);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|AI")
	bool Server_FindNextPatrolPoint(FVector& OutPoint);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|AI")
	void Server_ApplySearchPoints(const TArray<FVector>& InSearchPoints);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|AI")
	bool Server_SelectSearchPoint(bool bAdvanceBeforeSelect, FVector& OutPoint);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|AI")
	bool Server_SetMovementProfile(FGameplayTag ProfileTag);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Combat")
	bool Server_StartSingleAttack();

	UFUNCTION(BlueprintCallable, Category="Monster|Animation")
	bool PlayMontage(UAnimMontage* Montage);

	UFUNCTION(BlueprintPure, Category="Monster|Animation")
	bool IsMontagePlaying(UAnimMontage* Montage) const;

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	bool HasValidTarget() const;

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	bool IsInAttackRange() const;

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	bool IsBeyondLeash() const;

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	bool HasLastKnownLocation() const { return bHasLastKnownLocation; }

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	bool IsDead() const;

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	bool IsSearchFinished() const;

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	bool IsInvestigateTimedOut() const;

	UFUNCTION(BlueprintPure, Category="Monster|Combat")
	bool IsAttackInProgress() const { return bAttackInProgress; }

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	EMonsterAIState GetAIState() const { return AIState; }

	bool IsStateTreeDriven() const { return bStateTreeDriven; }

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	AActor* GetTargetActor() const { return TargetActor; }

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	FVector GetLastKnownLocation() const { return LastKnownLocation; }

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	FVector GetAnchorLocation() const { return AnchorLocation; }

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	float GetAttackRange() const { return Definition.AI.AttackRange; }

	UFUNCTION(BlueprintPure, Category="Monster|AI")
	float GetStateElapsedSeconds() const;

	const FMonsterDefinition& GetDefinition() const { return Definition; }
	const TArray<FVector>& GetSearchPoints() const { return SearchPoints; }
	int32 GetSearchIndex() const { return SearchIndex; }
	AMonsterCharacter* GetMonsterOwner() const;
	AMonsterAIController* GetMonsterController() const;

	UPROPERTY(BlueprintAssignable, Category="Monster|AI")
	FMonsterAIStateChanged OnAIStateChanged;

	UPROPERTY(BlueprintAssignable, Category="Monster|AI")
	FMonsterTargetChanged OnTargetChanged;

private:
	void TickFallbackAI();
	void TransitionTo(EMonsterAIState NewState);
	void OnEnterState(EMonsterAIState NewState);
	bool RequestMoveToLocation(const FVector& Location, float AcceptanceRadius);
	bool RequestMoveToActor(AActor* Actor, float AcceptanceRadius);
	void CheckMoveTimeout();
	void HandleMoveFailure();
	void ClearMoveTracking();
	bool HasReached(const FVector& Location, float AcceptanceRadius) const;
	void BuildSearchPoints();
	bool BuildFlankPoint(FVector& OutPoint) const;
	void PerformAttackHit();
	void FinishAttack();
	void SendStateTreeEvent(FGameplayTag EventTag) const;
	bool IsTargetAllowed(AActor* Actor) const;
	bool IsTargetAlive(AActor* Actor) const;

	UFUNCTION()
	void OnRep_AIState(EMonsterAIState OldState);

	UFUNCTION()
	void OnRep_TargetActor(AActor* OldTarget);

	UPROPERTY(ReplicatedUsing=OnRep_AIState)
	EMonsterAIState AIState = EMonsterAIState::Idle;

	UPROPERTY(ReplicatedUsing=OnRep_TargetActor)
	TObjectPtr<AActor> TargetActor;

	UPROPERTY(Replicated)
	bool bTargetConfirmed = false;

	UPROPERTY(Replicated)
	FVector LastKnownLocation = FVector::ZeroVector;

	UPROPERTY(Replicated)
	bool bHasLastKnownLocation = false;

	UPROPERTY(Replicated)
	FVector AnchorLocation = FVector::ZeroVector;

	FMonsterDefinition Definition;
	TArray<FVector> PatrolPoints;
	TArray<FVector> SearchPoints;
	int32 PatrolIndex = INDEX_NONE;
	int32 SearchIndex = 0;
	bool bSearchInitialized = false;
	FVector CurrentMoveGoal = FVector::ZeroVector;
	FVector InvestigationLocation = FVector::ZeroVector;
	FVector FlankLocation = FVector::ZeroVector;
	float StateEnteredWorldTime = 0.0f;
	float NextDecisionWorldTime = 0.0f;
	float NextAttackAllowedWorldTime = 0.0f;
	bool bInitialized = false;
	bool bStateTreeDriven = false;
	bool bAttackInProgress = false;
	bool bAttackHitApplied = false;
	bool bMovePending = false;
	FAIRequestID MoveRequestId;
	int32 MoveRetryCount = 0;
	float MoveProgressWorldTime = 0.0f;
	float LastMoveAcceptanceRadius = 0.0f;
	FVector LastMoveLocation = FVector::ZeroVector;
	FVector MoveProgressLocation = FVector::ZeroVector;
	TWeakObjectPtr<AActor> LastMoveActor;
	FTimerHandle AttackHitTimer;
	FTimerHandle AttackFinishedTimer;
};

