
#pragma once

#include "NativeGameplayTags.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"

namespace RobotSaveGameTags
{
	/** 服务级世界注册表存档槽。 */
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_WorldRegistry);
	/** 玩家账号唯一角色档案存档槽。 */
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_CharacterProfile);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_None);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_DynamicData);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_Currency);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_Item);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_Shop);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_Task);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_Harvest);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_TreasureChest);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_DeathDrop);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Player_TalentTree);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Game_MechanicalCore);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_Building);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_TreasureChest);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_DungeonContainer);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_Crafting);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_WorldTime);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_Harvest);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_NPC);
	/** 大世界怪物刷新与复活状态存档槽。 */
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_Monster);
	/** 大世界随机事件盒子冷却与掉落状态存档槽。 */
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SaveGame_Service_RandomEventBox);
	ROBOT_API FGameplayTag FindTagByString(const FString& TagString, bool bMatchPartialString = false);
	ROBOT_API FString GetTagString(const FGameplayTag& Tag);
}
