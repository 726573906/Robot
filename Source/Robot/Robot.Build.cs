// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Robot : ModuleRules
{
	public Robot(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreOnline",
			"CoreUObject",
			"Engine",
			"GameplayTags",
			"InputCore",
			"EnhancedInput",
			"ImageCore",
			"RHI",
			"RenderCore",
			"ImageWrapper",
			"ModularGameplay",
			"ModularGameplayActors",
			"EngineSettings",
			"GameFeatures",
			"DeveloperSettings",
			"CommonUser",
			"Niagara",
			"CommonUI",
			"GameplayTasks",
			"ApplicationCore",
			"PhysicsCore",
			"AIModule",
			"NavigationSystem",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"DataRegistry",
			"ReplicationGraph",
			"SignificanceManager",
			"Hotfix",
			"ControlFlows",
			"GameplayAbilities",
			"GameplayMessageRuntime",
			"GameSettings",
			"NetCore",
			"AsyncLoadingScreen",
			"CommonLoadingScreen",
			"OnlineSubsystem",
			"OnlineSubsystemUtils",
			"OnlineServicesInterface",
			"OnlineSubsystemSteam", // Steam 平台的 OSS 实现
			"AudioModulation",
			"LevelSequence",
			"MovieScene",
			"MediaAssets",
			"UMG",
		});
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ImageCore",
			"ImageWrapper",
			"CommonUser",
			"GameplayAbilities",
			"GameplayTags",
			"GameplayTasks",
			"HTTP",
			"ModularGameplayActors",
			"UIModule",
			"AsyncLoadingScreen",
			"CommonLoadingScreen",
			"DataCache",
			"OnlineSubsystem",
			"OnlineSubsystemUtils",
			"OnlineSubsystemSteam", // Steam 平台的 OSS 实现
			"AudioModulation",
		});

		// ReEnvEditorLibrary 的编辑器实现只在 Editor Target 中参与编译，
		// 避免 Game/Server/Shipping 目标携带 UnrealEd 等编辑器模块。
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"UnrealEd",
				"BlueprintGraph",
				"KismetCompiler",
				"EditorSubsystem",
				"AssetTools",
				"Kismet",
			});
		}
	}
}
