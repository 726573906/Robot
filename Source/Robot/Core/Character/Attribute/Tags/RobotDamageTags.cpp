// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotDamageTags.h"

namespace RobotDamageTags
{
	//伤害类型tags
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DamageType_Core, "DamageType.Core", "核心伤害类型");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DamageType_Structure, "DamageType.Structure", "结构伤害类型");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DamageType_Energy, "DamageType.Energy", "能量伤害类型");

	//技能效果tags
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SkillEffect_Damage, "SkillEffect.Damage", "伤害");

	//角色技能表现tags
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SkillEffect_Hit_HitReact, "SkillEffect.Hit.HitReact", "受击反应效果");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SkillEffect_Hit_Predicted, "SkillEffect.Hit.Predicted", "预测命中特效");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SkillEffect_Hit_StopHit, "SkillEffect.Hit.StopHit", "停止预测特效");

	bool IsRobotAttributeDamageType(const FGameplayTag& Tag)
	{
		return Tag == DamageType_Core || Tag == DamageType_Structure || Tag == DamageType_Energy;
	}
}
