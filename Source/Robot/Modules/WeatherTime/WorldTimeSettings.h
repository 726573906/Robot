#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "WeatherTimeTypes.h"
#include "WorldTimeSettings.generated.h"

/** 项目设置中的世界昼夜、季节和天气配置。 */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="World Time, Seasons and Weather"))
class ROBOT_API UWorldTimeSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UWorldTimeSettings();

	/** 查询或计算 Get。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	static UWorldTimeSettings* Get() { return GetMutableDefault<UWorldTimeSettings>(); }

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Day Night", meta=(ClampMin="0.1"))
	float RealMinutesPerGameDay = 10.0f;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Day Night", meta=(ClampMin="0.0", ClampMax="24.0"))
	float DayStartHour = 6.0f;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Day Night", meta=(ClampMin="0.0", ClampMax="24.0"))
	float NightStartHour = 18.0f;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Season Weather", meta=(TitleProperty="SeasonId"))
	TArray<FSeasonWeatherConfig> Seasons;
};
