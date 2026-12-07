#pragma once

#include "NativeGameplayTags.h"

/** 建筑维修任务与请求类型的 Native Gameplay Tag。 */
namespace RobotRepairTags
{
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(RepairType_CoreItem);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(RepairType_PlayerAttribute);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(RepairOperation_StartCore);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(RepairOperation_StartPlayerAttribute);

	ROBOT_API bool IsRepairType(const FGameplayTag& Tag);
}
