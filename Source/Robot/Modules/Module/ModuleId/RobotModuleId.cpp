// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotModuleId.h"

#include "Robot/RobotLogChannels.h"

namespace RobotModuleId
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_StartGame, "ModuleId.Base.StartGame", "游戏开始界面");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_QuitGame, "ModuleId.Base.QuitGame", "游戏退出界面");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_LocalGame, "ModuleId.Base.LocalGame", "本地游戏界面");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_OnlineGame, "ModuleId.Base.OnlineGame", "在线游戏界面");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_GameSetting, "ModuleId.Base.GameSetting", "游戏设置界面");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_GameHelper, "ModuleId.Base.GameHelper", "游戏帮助界面");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_GameNews, "ModuleId.Base.GameNews", "游戏新闻界面");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ModuleId_Base_Main, "ModuleId.Base.Main", "游戏主界面");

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
}
