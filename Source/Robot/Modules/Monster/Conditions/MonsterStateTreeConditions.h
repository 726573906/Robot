#pragma once

#include "CoreMinimal.h"
#include "Conditions/StateTreeAIConditionBase.h"
#include "MonsterStateTreeConditions.generated.h"

USTRUCT(meta=(DisplayName="Monster Has Valid Target", Category="Monster|Target"))
struct ROBOT_API FMonsterSTC_HasValidTarget : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta=(DisplayName="Monster Is In Attack Range", Category="Monster|Combat"))
struct ROBOT_API FMonsterSTC_IsInAttackRange : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta=(DisplayName="Monster Is Beyond Leash", Category="Monster|Movement"))
struct ROBOT_API FMonsterSTC_IsBeyondLeash : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta=(DisplayName="Monster Has Last Known Location", Category="Monster|Target"))
struct ROBOT_API FMonsterSTC_HasLastKnownLocation : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta=(DisplayName="Monster Is Dead", Category="Monster|Death"))
struct ROBOT_API FMonsterSTC_IsDead : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta=(DisplayName="Monster Search Finished", Category="Monster|Target"))
struct ROBOT_API FMonsterSTC_SearchFinished : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

USTRUCT(meta=(DisplayName="Monster Investigate Timeout", Category="Monster|Target"))
struct ROBOT_API FMonsterSTC_InvestigateTimeout : public FStateTreeAIConditionBase
{
	GENERATED_BODY()
	virtual bool TestCondition(FStateTreeExecutionContext& Context) const override;
};

