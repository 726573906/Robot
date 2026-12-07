
#pragma once

#include "NativeGameplayTags.h"

namespace RobotModuleId
{
	ROBOT_API FGameplayTag FindTagByString(const FString& TagString, bool bMatchPartialString = false);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_StartGame);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_QuitGame);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_LocalGame);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_OnlineGame);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_GameSetting);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_GameHelper);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_GameNews);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ModuleId_Base_Main);
};
