#include "RobotAttributeSystemSettings.h"

#include "Tags/RobotAttributeSystemTags.h"

const FRobotTemperatureLevelConfig* URobotAttributeSystemSettings::FindTemperatureLevel(
	const float Temperature) const
{
	const FRobotTemperatureLevelConfig* Best = nullptr;
	for (const FRobotTemperatureLevelConfig& Config : TemperatureLevels)
	{
		if (FMath::IsFinite(Config.MinTemperature) && FMath::IsFinite(Config.MaxTemperature)
			&& FMath::IsFinite(Config.OutputPowerCoefficient)
			&& FMath::IsFinite(Config.EnergyConsumptionDeltaPerSecond)
			&& Config.MinTemperature < Config.MaxTemperature && Config.OutputPowerCoefficient >= 0.0f
			&& Temperature >= Config.MinTemperature && Temperature < Config.MaxTemperature
			&& (!Best || Config.Level > Best->Level))
		{
			Best = &Config;
		}
	}
	return Best;
}

const FRobotBuffConfig* URobotAttributeSystemSettings::FindBuff(const FGameplayTag BuffId) const
{
	if (!BuffId.IsValid()) return nullptr;
	const FRobotBuffConfig* Found = nullptr;
	for (const FRobotBuffConfig& Config : Buffs)
	{
		if (Config.BuffId != BuffId) continue;
		if (Found || !IsBuffConfigValid(Config)) return nullptr;
		Found = &Config;
	}
	return Found;
}

bool URobotAttributeSystemSettings::IsBuffConfigValid(const FRobotBuffConfig& Config)
{
	if (!Config.BuffId.IsValid() || !RobotAttributeSystemTags::IsBuffType(Config.Type)
		|| !RobotAttributeSystemTags::IsBuffMode(Config.Mode) || Config.FixedLevel <= 0
		|| !FMath::IsFinite(Config.LevelChangeSeconds) || Config.LevelChangeSeconds <= 0.0f
		|| !FMath::IsFinite(Config.DurationSeconds) || Config.Levels.IsEmpty())
	{
		return false;
	}
	TSet<int32> SeenLevels;
	int32 MaxLevel = 0;
	for (const FRobotBuffLevelConfig& Level : Config.Levels)
	{
		if (Level.Level <= 0 || SeenLevels.Contains(Level.Level)
			|| !FMath::IsFinite(Level.ValuePerSecond) || Level.ValuePerSecond < 0.0f
			|| !FMath::IsFinite(Level.TargetTemperature) || !FMath::IsFinite(Level.MoveSpeedDelta))
		{
			return false;
		}
		SeenLevels.Add(Level.Level);
		MaxLevel = FMath::Max(MaxLevel, Level.Level);
	}
	if (!SeenLevels.Contains(Config.FixedLevel)) return false;
	for (int32 Level = 1; Level <= MaxLevel; ++Level)
	{
		if (!SeenLevels.Contains(Level)) return false;
	}
	return true;
}

float URobotAttributeSystemSettings::GetLoadSpeedMultiplier(const float LoadRatio) const
{
	const float SafeRatio = FMath::Max(0.0f, FMath::IsFinite(LoadRatio) ? LoadRatio : 0.0f);
	const FRobotLoadSpeedInterval* Best = nullptr;
	for (const FRobotLoadSpeedInterval& Interval : LoadSpeedIntervals)
	{
		if (FMath::IsFinite(Interval.MinLoadRatio) && FMath::IsFinite(Interval.MaxLoadRatio)
			&& FMath::IsFinite(Interval.MoveSpeedMultiplier) && Interval.MinLoadRatio >= 0.0f
			&& Interval.MinLoadRatio < Interval.MaxLoadRatio && Interval.MoveSpeedMultiplier >= 0.0f
			&& SafeRatio >= Interval.MinLoadRatio && SafeRatio < Interval.MaxLoadRatio)
		{
			if (!Best || Interval.MinLoadRatio > Best->MinLoadRatio) Best = &Interval;
		}
	}
	if (Best) return Best->MoveSpeedMultiplier;
	return SafeRatio <= 1.0f ? 1.0f : 0.0f;
}
