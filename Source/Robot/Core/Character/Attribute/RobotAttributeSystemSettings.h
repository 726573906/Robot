#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "RobotAttributeSystemTypes.h"
#include "RobotAttributeSystemSettings.generated.h"

/** 属性、温度、Buff 和恢复道具的全局数据配置。 */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Robot Attribute System"))
class ROBOT_API URobotAttributeSystemSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** 获取只读的全局属性系统默认配置对象。 */
	UFUNCTION(BlueprintPure, Category="Robot|Attributes")
	static const URobotAttributeSystemSettings* Get() { return GetDefault<URobotAttributeSystemSettings>(); }

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Temperature")
	float DefaultStandardTemperature = 20.0f;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Temperature")
	TMap<FName, float> SeasonStandardTemperatures;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Temperature", meta=(ClampMin="0.0"))
	float DefaultHeatDissipationPerSecond = 0.2f;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Temperature", meta=(ClampMin="0.0"))
	float DefaultHeatRecoveryPerSecond = 0.2f;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Temperature", meta=(ClampMin="0.0001"))
	float DefaultStandardTemperatureReturnPerSecond = 0.2f;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Temperature")
	TArray<FRobotTemperatureLevelConfig> TemperatureLevels;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Buff", meta=(TitleProperty="BuffId"))
	TArray<FRobotBuffConfig> Buffs;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Recovery")
	TMap<FString, float> EnergyRecoveryItems;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Load", meta=(ClampMin="0.0"))
	float BaseCarryCapacity = 100.0f;
	/** 按 CurrentWeight / CarryCapacity 匹配；区间采用 [Min, Max)。 */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Load", meta=(TitleProperty="MinLoadRatio"))
	TArray<FRobotLoadSpeedInterval> LoadSpeedIntervals;

	const FRobotTemperatureLevelConfig* FindTemperatureLevel(float Temperature) const;
	const FRobotBuffConfig* FindBuff(FGameplayTag BuffId) const;
	static bool IsBuffConfigValid(const FRobotBuffConfig& Config);
	float GetLoadSpeedMultiplier(float LoadRatio) const;
};

