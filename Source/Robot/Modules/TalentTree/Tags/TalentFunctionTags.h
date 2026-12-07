#pragma once

#include "NativeGameplayTags.h"

namespace TalentFunctionTags
{
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(CoreSlots);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(InventorySlots);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BaseAttribute);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DataParsingLevel);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveSpeed);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(CarryCapacity);
	ROBOT_API bool IsTalentFunction(FGameplayTag Tag);
}
