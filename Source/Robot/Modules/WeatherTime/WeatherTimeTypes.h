#pragma once

#include "CoreMinimal.h"
#include "WeatherTimeTypes.generated.h"

/** 某种天气在指定季节中的相对出现概率；同季节内按所有正权重归一化抽取。 */
USTRUCT(BlueprintType)
struct FWeatherProbabilityConfig
{
	GENERATED_BODY()

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Weather")
	FName WeatherId = NAME_None;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Weather", meta=(ClampMin="0.0"))
	float ProbabilityWeight = 1.0f;
};

/** 一个季节及其天气概率配置。季节数组长度即季节数量，数组顺序即循环顺序。 */
USTRUCT(BlueprintType)
struct FSeasonWeatherConfig
{
	GENERATED_BODY()

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Season")
	FName SeasonId = NAME_None;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Season", meta=(ClampMin="1"))
	int32 DurationDays = 30;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Season")
	TArray<FWeatherProbabilityConfig> WeatherProbabilities;
};

/** 由服务器生成并复制给所有客户端的当前日历、天气与次日预报。 */
USTRUCT(BlueprintType)
struct FWorldCalendarSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	int64 DayNumber = 1;

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	int32 SeasonNumber = 1;

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	FName SeasonId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	int32 DayInSeason = 1;

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	int32 SeasonDurationDays = 1;

	UPROPERTY(BlueprintReadOnly, Category="Weather")
	FName CurrentWeatherId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category="Weather")
	FName NextWeatherId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category="Weather")
	FName NextDaySeasonId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	float RealMinutesPerGameDay = 10.0f;

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	float DayStartHour = 6.0f;

	UPROPERTY(BlueprintReadOnly, Category="World Time")
	float NightStartHour = 18.0f;

	bool Equals(const FWorldCalendarSnapshot& Other) const
	{
		return DayNumber == Other.DayNumber && SeasonNumber == Other.SeasonNumber
			&& SeasonId == Other.SeasonId && DayInSeason == Other.DayInSeason
			&& SeasonDurationDays == Other.SeasonDurationDays
			&& CurrentWeatherId == Other.CurrentWeatherId && NextWeatherId == Other.NextWeatherId
			&& NextDaySeasonId == Other.NextDaySeasonId
			&& FMath::IsNearlyEqual(RealMinutesPerGameDay, Other.RealMinutesPerGameDay)
			&& FMath::IsNearlyEqual(DayStartHour, Other.DayStartHour)
			&& FMath::IsNearlyEqual(NightStartHour, Other.NightStartHour);
	}
};
