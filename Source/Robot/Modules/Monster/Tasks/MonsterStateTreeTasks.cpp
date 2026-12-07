#include "MonsterStateTreeTasks.h"

#include "AIController.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "Robot/Modules/Monster/MonsterAIController.h"
#include "Robot/Modules/Monster/MonsterRuntimeComponent.h"
#include "StateTreeAsyncExecutionContext.h"
#include "StateTreeExecutionContext.h"

namespace
{
	UMonsterRuntimeComponent* GetTaskRuntime(FStateTreeExecutionContext& Context)
	{
		const AMonsterAIController* Controller = Cast<AMonsterAIController>(Context.GetOwner());
		return Controller ? Controller->GetMonsterRuntime() : nullptr;
	}
}

EStateTreeRunStatus FMonsterSTT_SetAIState::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	return Runtime && Runtime->Server_SetAIState(State)
		? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FMonsterSTT_FindNextPatrolPoint::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	return Runtime && Runtime->Server_FindNextPatrolPoint(Data.NextPatrolPoint)
		? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FMonsterSTT_SetMovementProfile::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	return Runtime && Runtime->Server_SetMovementProfile(ProfileTag)
		? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FMonsterSTT_UpdateTargetData::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	const FInstanceDataType& Data = Context.GetInstanceData(*this);
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	if (!Runtime) return EStateTreeRunStatus::Failed;
	if (Data.TargetActor) return Runtime->Server_SetTargetActor(Data.TargetActor, Data.bTargetConfirmed)
		? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed;
	Runtime->Server_SetInvestigationLocation(Data.LastKnownLocation);
	return EStateTreeRunStatus::Succeeded;
}

EStateTreeRunStatus FMonsterSTT_RunEnvQuery::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	AAIController* Controller = Cast<AMonsterAIController>(Context.GetOwner());
	if (!Runtime || !Controller || !Data.Query) return EStateTreeRunStatus::Failed;
	Data.SearchPoints.Reset();
	Data.BestLocation = FVector::ZeroVector;
	FEnvQueryRequest Request(Data.Query, Controller->GetPawn());
	if (!Data.RadiusParamName.IsNone())
	{
		Request.SetFloatParam(Data.RadiusParamName, FMath::Max(0.0f, Data.SearchRadius));
	}
	Data.RequestId = Request.Execute(EEnvQueryRunMode::AllMatching,
		FQueryFinishedSignature::CreateLambda([WeakContext = Context.MakeWeakExecutionContext()](TSharedPtr<FEnvQueryResult> Result) mutable
		{
			const FStateTreeStrongExecutionContext StrongContext = WeakContext.MakeStrongExecutionContext();
			if (FInstanceDataType* DataPtr = StrongContext.GetInstanceDataPtr<FInstanceDataType>())
			{
				DataPtr->RequestId = INDEX_NONE;
				if (Result && Result->IsSuccessful())
				{
					Result->GetAllAsLocations(DataPtr->SearchPoints);
					for (const FVector& Point : DataPtr->SearchPoints)
					{
						if (Point.ContainsNaN()) continue;
						DataPtr->BestLocation = Point;
						break;
					}
				}
				const TStrongObjectPtr<UObject> Owner = StrongContext.GetOwner();
				const AMonsterAIController* MonsterController = Cast<AMonsterAIController>(Owner.Get());
				if (UMonsterRuntimeComponent* RuntimePtr = MonsterController
					? MonsterController->GetMonsterRuntime() : nullptr)
				{
					RuntimePtr->Server_ApplySearchPoints(DataPtr->SearchPoints);
				}
				StrongContext.FinishTask(Result && Result->IsSuccessful()
					? EStateTreeFinishTaskType::Succeeded : EStateTreeFinishTaskType::Failed);
			}
		}));
	return Data.RequestId != INDEX_NONE ? EStateTreeRunStatus::Running : EStateTreeRunStatus::Failed;
}

void FMonsterSTT_RunEnvQuery::ExitState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	if (Data.RequestId != INDEX_NONE)
	{
		if (UEnvQueryManager* QueryManager = UEnvQueryManager::GetCurrent(Context.GetOwner()))
		{
			QueryManager->AbortQuery(Data.RequestId);
		}
		Data.RequestId = INDEX_NONE;
	}
}

EStateTreeRunStatus FMonsterSTT_SelectSearchPoint::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	FInstanceDataType& Data = Context.GetInstanceData(*this);
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	return Runtime && Runtime->Server_SelectSearchPoint(Data.bAdvanceBeforeSelect, Data.SearchPoint)
		? EStateTreeRunStatus::Succeeded : EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FMonsterSTT_Attack::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	return Runtime && Runtime->Server_StartSingleAttack()
		? EStateTreeRunStatus::Running : EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FMonsterSTT_Attack::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	if (!Runtime) return EStateTreeRunStatus::Failed;
	return Runtime->IsAttackInProgress() ? EStateTreeRunStatus::Running : EStateTreeRunStatus::Succeeded;
}

EStateTreeRunStatus FMonsterSTT_PlayMontage::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	const FInstanceDataType& Data = Context.GetInstanceData(*this);
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	return Runtime && Data.Montage && Runtime->PlayMontage(Data.Montage)
		? EStateTreeRunStatus::Running : EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FMonsterSTT_PlayMontage::Tick(FStateTreeExecutionContext& Context, const float DeltaTime) const
{
	const FInstanceDataType& Data = Context.GetInstanceData(*this);
	UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context);
	if (!Runtime) return EStateTreeRunStatus::Failed;
	return Runtime->IsMontagePlaying(Data.Montage) ? EStateTreeRunStatus::Running : EStateTreeRunStatus::Succeeded;
}

EStateTreeRunStatus FMonsterSTT_ClearTargetData::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	if (UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context))
	{
		Runtime->Server_ClearTargetData();
		return EStateTreeRunStatus::Succeeded;
	}
	return EStateTreeRunStatus::Failed;
}

EStateTreeRunStatus FMonsterSTT_Die::EnterState(FStateTreeExecutionContext& Context,
	const FStateTreeTransitionResult& Transition) const
{
	if (UMonsterRuntimeComponent* Runtime = GetTaskRuntime(Context))
	{
		Runtime->Server_HandleDeath();
		if (AMonsterAIController* Controller = Cast<AMonsterAIController>(Context.GetOwner()))
		{
			Controller->StopMonsterLogic(TEXT("Monster Dead state completed"));
		}
		return EStateTreeRunStatus::Succeeded;
	}
	return EStateTreeRunStatus::Failed;
}
