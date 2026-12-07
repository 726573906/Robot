
#pragma once

#include "NativeGameplayTags.h"


namespace RobotDamageTags
{
	ROBOT_API bool IsRobotAttributeDamageType(const FGameplayTag& Tag);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DamageType_Core);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DamageType_Structure);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DamageType_Energy);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillEffect_Damage);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillEffect_Hit_HitReact);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillEffect_Hit_Predicted);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillEffect_Hit_StopHit);
}
