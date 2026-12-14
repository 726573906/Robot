#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Tags/RobotAttributeSystemTags.h"
#include "RobotAttributeSystemTypes.generated.h"

USTRUCT(BlueprintType)
struct ROBOT_API FRobotLoadSpeedInterval
{
	GENERATED_BODY()
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0.0"))
	float MinLoadRatio = 0.0f;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0.0"))
	float MaxLoadRatio = 1.0f;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0.0"))
	float MoveSpeedMultiplier = 1.0f;
};

/** 温度等级同时决定输出功率乘数和每秒能耗的加减量。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRobotTemperatureLevelConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 Level = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MinTemperature = -273.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MaxTemperature = 10000.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float OutputPowerCoefficient = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float EnergyConsumptionDeltaPerSecond = 0.0f;
};

/** 单个 Buff 等级对应的一组效果参数。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRobotBuffLevelConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="1"))
	int32 Level = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float ValuePerSecond = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float TargetTemperature = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MoveSpeedDelta = 0.0f;
};

/** 一个数据驱动 Buff 的完整等级、模式与持续时间配置。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRobotBuffConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="Robot.Buff"))
	FGameplayTag BuffId;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="Robot.Buff.Type"))
	FGameplayTag Type = RobotAttributeSystemTags::BuffType_ArmorCorrosion;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="Robot.Buff.Mode"))
	FGameplayTag Mode = RobotAttributeSystemTags::BuffMode_Fixed;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="1"))
	int32 FixedLevel = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.1"))
	float LevelChangeSeconds = 5.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float DurationSeconds = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bPersistThroughSave = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FRobotBuffLevelConfig> Levels;
};

/** 服务器权威、客户端只读的 Buff 运行态和存档快照。 */
USTRUCT(BlueprintType)
struct ROBOT_API FActiveRobotBuff
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Categories="Robot.Buff"))
	FGameplayTag BuffId;
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	FName SourceId = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(Categories="Robot.Buff.Type"))
	FGameplayTag Type = RobotAttributeSystemTags::BuffType_ArmorCorrosion;
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	int32 Level = 1;
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	float RemainingSeconds = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	float LevelElapsedSeconds = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	float LevelChangeSecondsOverride = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	bool bPermanent = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	bool bDecaying = false;
};

/** 单次权威属性伤害的网络同步快照。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRobotDamageEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	int32 Sequence = 0;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="DamageType"))
	FGameplayTag DamageType;
	UPROPERTY(BlueprintReadOnly)
	float RequestedDamage = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	float AppliedDamage = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	TObjectPtr<AActor> Instigator = nullptr;
};

/** 已装备核心的轻量复制状态，供 UI 和表现层使用。 */
USTRUCT(BlueprintType)
struct ROBOT_API FReplicatedMechanicalCoreState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FString CoreKey;
	UPROPERTY(BlueprintReadOnly)
	FString CoreConfigId;
	/** 核心主动技能标签；无效表示该核心不可切换使用。 */
	UPROPERTY(BlueprintReadOnly, meta=(Categories="Skill"))
	FGameplayTag SkillTag;
	/** 核心总属性归零时视为损坏，核心功能不可使用；部分损失仅用于破碎表现。 */
	UPROPERTY(BlueprintReadOnly)
	bool bIsDamaged = false;
	UPROPERTY(BlueprintReadOnly)
	int32 SlotIndex = INDEX_NONE;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="XAttrKey"))
	TMap<FGameplayTag, float> CurrentAttributes;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="XAttrKey"))
	TMap<FGameplayTag, float> MaxAttributes;
	UPROPERTY(BlueprintReadOnly)
	float DamageShareWeight = 1.0f;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="Robot.Core.Equipment"))
	FGameplayTag EquipmentType = RobotAttributeSystemTags::CoreEquipment_Defense;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="DamageType"))
	FGameplayTagContainer DamageTypes;
	UPROPERTY(BlueprintReadOnly)
	float AttackTemperatureDelta = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	float SkillEnergyCost = 0.0f;
};

/** 角色当前进入的单个温度盒在 ASC 中保存的服务器运行态。 */
USTRUCT()
struct FRobotTemperatureSourceState
{
	GENERATED_BODY()

	UPROPERTY()
	FName SourceId = NAME_None;
	UPROPERTY(meta=(Categories="Robot.Temperature.Volume"))
	FGameplayTag Mode = RobotAttributeSystemTags::TemperatureVolume_Fixed;
	UPROPERTY()
	int32 Priority = 0;
	UPROPERTY()
	float FixedTemperature = 0.0f;
	UPROPERTY()
	TArray<float> LevelTemperatures;
	UPROPERTY()
	int32 CurrentLevel = 0;
	UPROPERTY()
	float ExitReturnRatePerSecond = 0.2f;
};

