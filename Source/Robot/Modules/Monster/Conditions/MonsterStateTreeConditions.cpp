#include "MonsterStateTreeConditions.h"

#include "Robot/Modules/Monster/MonsterAIController.h"
#include "Robot/Modules/Monster/MonsterRuntimeComponent.h"
#include "StateTreeExecutionContext.h"

namespace
{
	UMonsterRuntimeComponent* GetRuntime(FStateTreeExecutionContext& Context)
	{
		const AMonsterAIController* Controller = Cast<AMonsterAIController>(Context.GetOwner());
		return Controller ? Controller->GetMonsterRuntime() : nullptr;
	}
}

bool FMonsterSTC_HasValidTarget::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (UMonsterRuntimeComponent* Runtime = GetRuntime(Context)) return Runtime->HasValidTarget();
	return false;
}

bool FMonsterSTC_IsInAttackRange::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (UMonsterRuntimeComponent* Runtime = GetRuntime(Context)) return Runtime->IsInAttackRange();
	return false;
}

bool FMonsterSTC_IsBeyondLeash::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (UMonsterRuntimeComponent* Runtime = GetRuntime(Context)) return Runtime->IsBeyondLeash();
	return false;
}

bool FMonsterSTC_HasLastKnownLocation::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (UMonsterRuntimeComponent* Runtime = GetRuntime(Context)) return Runtime->HasLastKnownLocation();
	return false;
}

bool FMonsterSTC_IsDead::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (UMonsterRuntimeComponent* Runtime = GetRuntime(Context)) return Runtime->IsDead();
	return true;
}

bool FMonsterSTC_SearchFinished::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (UMonsterRuntimeComponent* Runtime = GetRuntime(Context)) return Runtime->IsSearchFinished();
	return true;
}

bool FMonsterSTC_InvestigateTimeout::TestCondition(FStateTreeExecutionContext& Context) const
{
	if (UMonsterRuntimeComponent* Runtime = GetRuntime(Context)) return Runtime->IsInvestigateTimedOut();
	return true;
}
