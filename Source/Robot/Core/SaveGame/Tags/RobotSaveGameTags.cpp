// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotSaveGameTags.h"
#include "Engine/EngineTypes.h"
#include "GameplayTagsManager.h"
#include "Robot/RobotLogChannels.h"

namespace RobotSaveGameTags
{
	//游戏数据
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_WorldRegistry,
		"SaveGame.Service.WorldRegistry", "服务世界注册表");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_CharacterProfile,
		"SaveGame.Player.CharacterProfile", "账号唯一角色档案");
	//个人数据
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_None, "SaveGame.Player.None", "Default数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_DynamicData, "SaveGame.Player.DynamicData", "玩家动态数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_Currency, "SaveGame.Player.Currency", "玩家数值货币");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_Item, "SaveGame.Player.Item", "玩家道具数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_Shop, "SaveGame.Player.Shop", "玩家商店数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_Task, "SaveGame.Player.Task", "玩家任务数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_Harvest, "SaveGame.Player.Harvest", "玩家采集数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_TreasureChest, "SaveGame.Player.TreasureChest", "宝箱");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_DeathDrop, "SaveGame.Player.DeathDrop", "死亡死亡道具");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Player_TalentTree, "SaveGame.Player.TalentTree", "玩家天赋树");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Game_MechanicalCore, "SaveGame.Game.MechanicalCore", "机械核心数据");

	//大世界
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_Building, "SaveGame.Service.Building", "大世界的建筑数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_TreasureChest, "SaveGame.Service.TreasureChest", "大世界共享宝箱数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_DungeonContainer, "SaveGame.Service.DungeonContainer", "副本容器刷新状态");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_Crafting, "SaveGame.Service.Crafting", "建筑合成子功能共享数据");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_WorldTime, "SaveGame.Service.WorldTime", "大世界权威时间");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_Harvest, "SaveGame.Service.Harvest", "大世界采集资源状态");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_NPC, "SaveGame.Service.NPC", "大世界 NPC 状态");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_Monster, "SaveGame.Service.Monster", "大世界怪物刷新与复活状态");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(SaveGame_Service_RandomEventBox,
		"SaveGame.Service.RandomEventBox", "大世界随机事件盒子冷却与掉落状态");

	FGameplayTag FindTagByString(const FString& TagString, bool bMatchPartialString)
	{
		const UGameplayTagsManager& Manager = UGameplayTagsManager::Get();
		FGameplayTag Tag = Manager.RequestGameplayTag(FName(*TagString), false);

		if (!Tag.IsValid() && bMatchPartialString)
		{
			FGameplayTagContainer AllTags;
			Manager.RequestAllGameplayTags(AllTags, true);

			for (const FGameplayTag& TestTag : AllTags)
			{
				if (TestTag.ToString().Contains(TagString))
				{
					UE_LOG(LogRobot, Display, TEXT("Could not find exact match for tag [%s] but found partial match on tag [%s]."), *TagString, *TestTag.ToString());
					Tag = TestTag;
					break;
				}
			}
		}

		return Tag;
	}

	FString GetTagString(const FGameplayTag& Tag)
	{
		const auto StringResId = Tag.ToString();
		const auto SResId = StringResId.Replace(TEXT("."), TEXT(""));
		return SResId;
	}
}
