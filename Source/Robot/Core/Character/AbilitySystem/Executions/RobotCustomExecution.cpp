// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotCustomExecution.h"
#include "Robot/RobotGameplayTags.h"
#include "Robot/Core/Character/Attribute/AttributeContainerFunctionLibrary.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"
#include "Robot/Modules/Monster/MonsterCharacter.h"

void URobotCustomExecution::Execute_Implementation(const FGameplayEffectCustomExecutionParameters& ExecutionParams, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const
{
#if WITH_SERVER_CODE
	// 获取源和目标的能力系统组件
	UAbilitySystemComponent* SourceASC = ExecutionParams.GetSourceAbilitySystemComponent();
	UAbilitySystemComponent* TargetASC = ExecutionParams.GetTargetAbilitySystemComponent();

	if (!SourceASC || !TargetASC)
	{
		return;
	}
	// 传送等服务器权威流程通过该标签提供无敌；伤害、受击和死亡响应全部跳过。
	if (TargetASC->HasMatchingGameplayTag(TAG_Gameplay_DamageImmunity))
	{
		return;
	}

	// 获取 Spec
	const FGameplayEffectSpec& Spec = ExecutionParams.GetOwningSpec();
	// 获取源和目标的属性集
	ExecuteByType(SourceASC, TargetASC, Spec, OutExecutionOutput);
	// 不进行客户端预测，服务器权威激活
	TryExecuteHitReact(ExecutionParams);
	TryExecuteDie(ExecutionParams);

#endif
}

void URobotCustomExecution::ExecuteByType(UAbilitySystemComponent* SourceASC, UAbilitySystemComponent* TargetASC, const FGameplayEffectSpec& Spec, FGameplayEffectCustomExecutionOutput& OutExecutionOutput) const
{
	(void)OutExecutionOutput;
	URobotAbilitySystemComponent* SourceAbility = Cast<URobotAbilitySystemComponent>(SourceASC);
	FGameplayTagContainer Types;
	FGameplayTagContainer EffectAssetTags;
	Spec.GetAllAssetTags(EffectAssetTags);
	if (EffectAssetTags.HasTagExact(RobotDamageTags::DamageType_Core))
		Types.AddTag(RobotDamageTags::DamageType_Core);
	if (EffectAssetTags.HasTagExact(RobotDamageTags::DamageType_Structure))
		Types.AddTag(RobotDamageTags::DamageType_Structure);
	if (EffectAssetTags.HasTagExact(RobotDamageTags::DamageType_Energy))
		Types.AddTag(RobotDamageTags::DamageType_Energy);
	if (Types.IsEmpty()) return;
	const float FinalDamage = SourceAbility ? SourceAbility->GetFinalDamage() : 0.0f;
	const float TemperatureCoefficient = SourceAbility ? SourceAbility->GetTemperatureOutputCoefficient() : 1.0f;
	const float Damage = FinalDamage * TemperatureCoefficient;
	if (!FMath::IsFinite(Damage) || Damage <= 0.0f) return;
	AActor* InstigatorActor = SourceAbility ? SourceAbility->GetAvatarActor() : nullptr;
	if (AMonsterCharacter* Monster = Cast<AMonsterCharacter>(TargetASC->GetAvatarActor()))
	{
		for (const FGameplayTag& Type : Types)
		{
			Monster->Server_ApplyMonsterDamage(Type, Damage, InstigatorActor);
		}
		return;
	}
	if (const auto TargetAbility = Cast<URobotAbilitySystemComponent>(TargetASC))
	{
		for (const FGameplayTag& Type : Types)
		{
			TargetAbility->Server_ApplyDamage(Type, Damage, InstigatorActor);
		}
	}
}

void URobotCustomExecution::TryExecuteHitReact(const FGameplayEffectCustomExecutionParameters& ExecutionParams) const
{
	if (UAbilitySystemComponent* TargetASC = ExecutionParams.GetTargetAbilitySystemComponent())
	{
		if (TargetASC->GetAvatarActor() && TargetASC->GetAvatarActor()->IsA<AMonsterCharacter>()) return;
		UAttributeContainerFunctionLibrary::StartHitEffect(TargetASC);
	}
}

void URobotCustomExecution::TryExecuteDie(const FGameplayEffectCustomExecutionParameters& ExecutionParams) const
{
	if (UAbilitySystemComponent* TargetASC = ExecutionParams.GetTargetAbilitySystemComponent())
	{
		if (TargetASC->GetAvatarActor() && TargetASC->GetAvatarActor()->IsA<AMonsterCharacter>()) return;
		bool bCheckSucceeded = false;
		if (UAttributeContainerFunctionLibrary::CheckDie(TargetASC, bCheckSucceeded) && bCheckSucceeded)
		{
			UAttributeContainerFunctionLibrary::StartDie(TargetASC);
		}
	}
}
