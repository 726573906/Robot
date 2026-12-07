#include "WorldTimeSettings.h"

UWorldTimeSettings::UWorldTimeSettings()
{
	// 提供可直接运行的单季节默认值；项目可在 Project Settings 中增删季节并配置天气权重。
	if (Seasons.IsEmpty())
	{
		FSeasonWeatherConfig& Season = Seasons.AddDefaulted_GetRef();
		Season.SeasonId = TEXT("DefaultSeason");
		Season.DurationDays = 30;
		FWeatherProbabilityConfig& Weather = Season.WeatherProbabilities.AddDefaulted_GetRef();
		Weather.WeatherId = TEXT("Clear");
		Weather.ProbabilityWeight = 1.0f;
	}
}
