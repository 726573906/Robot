#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "WorldTimeSaveGame.generated.h"

/** 世界命名空间内共享的权威时间存档。 */
UCLASS()
class ROBOT_API UWorldTimeSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	double TotalTimeSeconds = 0.0;

	UPROPERTY()
	int64 WeatherDayNumber = 0;

	UPROPERTY()
	FName CurrentWeatherId = NAME_None;

	UPROPERTY()
	FName NextWeatherId = NAME_None;

	UPROPERTY()
	int32 WeatherSeed = 0;

	virtual bool ValidateSaveData() const override
	{
		if (!Super::ValidateSaveData() || !FMath::IsFinite(TotalTimeSeconds) || TotalTimeSeconds < 0.0)
		{
			return false;
		}
		const bool bLegacyWeatherState = WeatherDayNumber == 0 && CurrentWeatherId.IsNone()
			&& NextWeatherId.IsNone() && WeatherSeed == 0;
		const bool bValidWeatherState = WeatherDayNumber >= 1 && !CurrentWeatherId.IsNone()
			&& !NextWeatherId.IsNone() && WeatherSeed != 0;
		return bLegacyWeatherState || bValidWeatherState;
	}
};
