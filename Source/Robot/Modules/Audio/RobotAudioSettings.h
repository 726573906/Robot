
#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "RobotAudioSettings.generated.h"

UENUM(BlueprintType)
enum class ERobotAudioType:uint8
{
	Music = 0,
	UI = 1,
	Master = 2,
	Dialogue = 3,
};
USTRUCT(BlueprintType)
struct FAudioConfigItem
{
	GENERATED_BODY()
public:
	UPROPERTY(config, EditAnywhere, meta = (AllowedClasses = "/Script/AudioModulation.SoundControlBus"))
	FSoftObjectPath ControlBus;
	
	UPROPERTY(config, EditAnywhere, meta = (AllowedClasses = "/Script/Engine.SoundClass"))
	FSoftObjectPath SoundClass;
};
/**
 * 
 */
UCLASS(config = Game, defaultconfig, meta = (DisplayName = "RobotAudioSettings"))
class ROBOT_API URobotAudioSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:

	UPROPERTY(config, EditAnywhere, Category = MixSettings, meta = (AllowedClasses = "/Script/AudioModulation.SoundControlBusMix"))
	FSoftObjectPath DefaultControlBusMix;

	UPROPERTY(config, EditAnywhere, Category = MixSettings)
	TMap<ERobotAudioType, FAudioConfigItem> AudioConfigMap;

	UPROPERTY(config, EditAnywhere, Category = Music, meta = (AllowedClasses = "/Script/Engine.DataTable"))
	FSoftObjectPath SoundConfigTable;
};
