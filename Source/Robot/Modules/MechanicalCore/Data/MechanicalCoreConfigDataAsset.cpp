// Fill out your copyright notice in the Description page of Project Settings.

#include "MechanicalCoreConfigDataAsset.h"

#include "Robot/Core/Character/AbilitySystem/RobotGameplayAbility.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeSystemTags.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"

bool UMechanicalCoreConfigDataAsset::GetCoreConfig(const FString& ItemId, FMechanicalCoreConfig& OutConfig) const
{
	if (ItemId.IsEmpty() || !IsValid(MechanicalCoreConfigs))
	{
		return false;
	}
	const FMechanicalCoreConfig* Config = MechanicalCoreConfigs->FindRow<FMechanicalCoreConfig>(
		FName(*ItemId), TEXT("MechanicalCoreConfigDataAsset::GetCoreConfig"));
	if (!Config || Config->Id != ItemId)
	{
		return false;
	}
	if (Config->Attributes.IsEmpty())
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : Config->Attributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}
	if (!RobotAttributeSystemTags::IsCoreEquipmentType(Config->EquipmentType)
		|| !FMath::IsFinite(Config->DamageShareWeight) || Config->DamageShareWeight <= 0.0f
		|| !FMath::IsFinite(Config->Weight) || Config->Weight < 0.0f
		|| !FMath::IsFinite(Config->AttackTemperatureDelta)
		|| !FMath::IsFinite(Config->SkillEnergyCost) || Config->SkillEnergyCost < 0.0f)
	{
		return false;
	}
	for (const FGameplayTag& DamageType : Config->DamageTypes)
	{
		if (!RobotDamageTags::IsRobotAttributeDamageType(DamageType)) return false;
	}
	for (const TPair<FGameplayTag, int32>& Resistance : Config->BuffResistanceLevels)
	{
		if (!RobotAttributeSystemTags::IsBuffType(Resistance.Key) || Resistance.Value < 0) return false;
	}
	for (const TPair<FGameplayTag, FMechanicalCoreAttributeRepairConfig>& Repair : Config->AttributeRepairs)
	{
		const float* RepairMaximum = Config->Attributes.Find(Repair.Key);
		if (!Repair.Key.IsValid() || !RepairMaximum || *RepairMaximum <= 0.0f
			|| Repair.Value.MaterialItemId.IsEmpty()
			|| !FMath::IsFinite(Repair.Value.RestorePerItem) || Repair.Value.RestorePerItem <= 0.0f)
		{
			return false;
		}
	}
	if (Config->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Defense
		&& (!Config->DamageTypes.IsEmpty() || !Config->SkillId.IsEmpty()
			|| !FMath::IsNearlyZero(Config->AttackTemperatureDelta) || !FMath::IsNearlyZero(Config->SkillEnergyCost)
			|| !Config->PetId.IsEmpty()))
	{
		return false;
	}
	if (Config->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Attack
		&& Config->DamageTypes.IsEmpty())
	{
		return false;
	}
	if (Config->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet
		&& Config->PetId.IsEmpty())
	{
		return false;
	}
	if (Config->EquipmentType != RobotAttributeSystemTags::CoreEquipment_Pet
		&& !Config->PetId.IsEmpty())
	{
		return false;
	}
	if (Config->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Radar
		&& (!Config->PetId.IsEmpty() || !Config->SkillId.IsEmpty()
			|| !Config->DamageTypes.IsEmpty() || !FMath::IsNearlyZero(Config->AttackTemperatureDelta)
			|| !FMath::IsNearlyZero(Config->SkillEnergyCost)))
	{
		return false;
	}
	// 宠物核心自带召唤主动能力，不能再占用同一个核心操作键配置 SkillId。
	if (Config->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet
		&& !Config->SkillId.IsEmpty())
	{
		return false;
	}
	OutConfig = *Config;
	return true;
}

bool UMechanicalCoreConfigDataAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!MechanicalCoreConfigs || MechanicalCoreConfigs->GetRowNames().IsEmpty())
	{
		OutError = TEXT("MechanicalCoreConfigs 未配置或没有核心行。");
		return false;
	}
	for (const FName RowName : MechanicalCoreConfigs->GetRowNames())
	{
		FMechanicalCoreConfig Configuration;
		if (!GetCoreConfig(RowName.ToString(), Configuration))
		{
			OutError = FString::Printf(TEXT("机械核心配置无效：%s。"), *RowName.ToString());
			return false;
		}
		for (const TPair<FGameplayTag, float>& Attribute : Configuration.Attributes)
		{
			if (Attribute.Value > 0.0f && !Configuration.AttributeRepairs.Contains(Attribute.Key))
			{
				OutError = FString::Printf(TEXT("机械核心 %s 的属性 %s 未配置维修材料。"), *Configuration.Id, *Attribute.Key.ToString());
				return false;
			}
		}
		if (!Configuration.SkillId.IsEmpty())
		{
			const FSoftClassPath* AbilityPath = SkillAbilityById.Find(Configuration.SkillId);
			if (!AbilityPath || !AbilityPath->IsValid())
			{
				OutError = FString::Printf(TEXT("机械核心 %s 的技能映射无效：%s。"), *Configuration.Id, *Configuration.SkillId);
				return false;
			}
		}
	}
	return true;
}

TSubclassOf<URobotGameplayAbility> UMechanicalCoreConfigDataAsset::ResolveSkillAbility(const FString& SkillId) const
{
	if (SkillId.IsEmpty())
	{
		return nullptr;
	}
	const FSoftClassPath* AbilityPath = SkillAbilityById.Find(SkillId);
	return AbilityPath ? AbilityPath->TryLoadClass<URobotGameplayAbility>() : nullptr;
}
