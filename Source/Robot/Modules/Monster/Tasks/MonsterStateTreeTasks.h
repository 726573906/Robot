#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Tasks/StateTreeAITask.h"
#include "../MonsterTypes.h"
#include "MonsterStateTreeTasks.generated.h"

class AActor;
class UAnimMontage;
class UEnvQuery;

USTRUCT(meta=(DisplayName="Monster Set AI State", Category="Monster|State"))
struct ROBOT_API FMonsterSTT_SetAIState : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Input)
	EMonsterAIState State = EMonsterAIState::Idle;

	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context,
		const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct ROBOT_API FMonsterSTT_FindNextPatrolPointInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Output)
	FVector NextPatrolPoint = FVector::ZeroVector;
};

USTRUCT(meta=(DisplayName="Monster Find Next Patrol Point", Category="Monster|Movement"))
struct ROBOT_API FMonsterSTT_FindNextPatrolPoint : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	using FInstanceDataType = FMonsterSTT_FindNextPatrolPointInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT(meta=(DisplayName="Monster Set Movement Profile", Category="Monster|Movement"))
struct ROBOT_API FMonsterSTT_SetMovementProfile : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, Category=Input, meta=(Categories="Monster.Movement"))
	FGameplayTag ProfileTag;
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct ROBOT_API FMonsterSTT_UpdateTargetDataInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Input)
	TObjectPtr<AActor> TargetActor = nullptr;

	UPROPERTY(EditAnywhere, Category=Input)
	FVector LastKnownLocation = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category=Input)
	bool bTargetConfirmed = true;
};

USTRUCT(meta=(DisplayName="Monster Update Target Data", Category="Monster|Target"))
struct ROBOT_API FMonsterSTT_UpdateTargetData : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	using FInstanceDataType = FMonsterSTT_UpdateTargetDataInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct ROBOT_API FMonsterSTT_RunEnvQueryInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Parameter)
	TObjectPtr<UEnvQuery> Query = nullptr;

	UPROPERTY(EditAnywhere, Category=Parameter)
	FName RadiusParamName = TEXT("SearchRadius");

	UPROPERTY(EditAnywhere, Category=Parameter, meta=(ClampMin="0.0"))
	float SearchRadius = 600.0f;

	UPROPERTY(EditAnywhere, Category=Output)
	TArray<FVector> SearchPoints;

	UPROPERTY(EditAnywhere, Category=Output)
	FVector BestLocation = FVector::ZeroVector;

	int32 RequestId = INDEX_NONE;
};

USTRUCT(meta=(DisplayName="Monster Run Environment Query", Category="Monster|Movement"))
struct ROBOT_API FMonsterSTT_RunEnvQuery : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	using FInstanceDataType = FMonsterSTT_RunEnvQueryInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual void ExitState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT()
struct ROBOT_API FMonsterSTT_SelectSearchPointInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Input)
	bool bAdvanceBeforeSelect = false;

	UPROPERTY(EditAnywhere, Category=Output)
	FVector SearchPoint = FVector::ZeroVector;
};

USTRUCT(meta=(DisplayName="Monster Select Search Point", Category="Monster|Movement"))
struct ROBOT_API FMonsterSTT_SelectSearchPoint : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	using FInstanceDataType = FMonsterSTT_SelectSearchPointInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context,
		const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT(meta=(DisplayName="Monster Attack", Category="Monster|Combat"))
struct ROBOT_API FMonsterSTT_Attack : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
};

USTRUCT()
struct ROBOT_API FMonsterSTT_PlayMontageInstanceData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Input)
	TObjectPtr<UAnimMontage> Montage = nullptr;
};

USTRUCT(meta=(DisplayName="Monster Play Montage", Category="Monster|Animation"))
struct ROBOT_API FMonsterSTT_PlayMontage : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	using FInstanceDataType = FMonsterSTT_PlayMontageInstanceData;
	virtual const UStruct* GetInstanceDataType() const override { return FInstanceDataType::StaticStruct(); }
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
	virtual EStateTreeRunStatus Tick(FStateTreeExecutionContext& Context, float DeltaTime) const override;
};

USTRUCT(meta=(DisplayName="Monster Clear Target Data", Category="Monster|Target"))
struct ROBOT_API FMonsterSTT_ClearTargetData : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

USTRUCT(meta=(DisplayName="Monster Die", Category="Monster|Death"))
struct ROBOT_API FMonsterSTT_Die : public FStateTreeAIActionTaskBase
{
	GENERATED_BODY()
	virtual EStateTreeRunStatus EnterState(FStateTreeExecutionContext& Context, const FStateTreeTransitionResult& Transition) const override;
};

