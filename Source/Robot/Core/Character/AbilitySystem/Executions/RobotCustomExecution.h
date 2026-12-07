
#pragma once

#include "CoreMinimal.h"
#include "GameplayEffectExecutionCalculation.h"
#include "RobotCustomExecution.generated.h"

/** 读取伤害类型 Gameplay Tag 并把技能伤害路由到对应属性的执行计算。 */
UCLASS(BlueprintType)
class ROBOT_API URobotCustomExecution : public UGameplayEffectExecutionCalculation
{
	GENERATED_BODY()

public:
	virtual void Execute_Implementation(const FGameplayEffectCustomExecutionParameters& ExecutionParams, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const override;

protected:
	virtual void ExecuteByType(UAbilitySystemComponent* SourceASC, UAbilitySystemComponent* TargetASC, const FGameplayEffectSpec& Spec, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const;
	virtual void TryExecuteHitReact(const FGameplayEffectCustomExecutionParameters& ExecutionParams) const;
	virtual void TryExecuteDie(const FGameplayEffectCustomExecutionParameters& ExecutionParams) const;
};
