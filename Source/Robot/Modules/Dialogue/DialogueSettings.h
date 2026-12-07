#pragma once

#include "CoreMinimal.h"
#include "RobotDialogueTypes.h"
#include "Engine/DeveloperSettings.h"
#include "DialogueSettings.generated.h"

class UDialogueAsset;

/** 对话资产注册表；仅保存软引用，不包含具体剧情内容。 */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Robot Dialogue"))
class ROBOT_API UDialogueSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(Config, EditAnywhere, Category="Dialogue")
	TArray<TSoftObjectPtr<UDialogueAsset>> DialogueAssets;

	UPROPERTY(Config, EditAnywhere, Category="Dialogue")
	TMap<FName, EDialogueGroupSelectionMode> GroupSelectionModes;

	static const UDialogueSettings* Get() { return GetDefault<UDialogueSettings>(); }
};

