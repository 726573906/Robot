#pragma once

#include "NativeGameplayTags.h"

/** 可由数据扩展的属性系统分类。流程状态枚举不放在这里。 */
namespace RobotAttributeSystemTags
{
	ROBOT_API bool IsDeathReason(const FGameplayTag& Tag);
	ROBOT_API bool IsBuffType(const FGameplayTag& Tag);
	ROBOT_API bool IsBuffMode(const FGameplayTag& Tag);
	ROBOT_API bool IsCoreEquipmentType(const FGameplayTag& Tag);
	ROBOT_API bool IsTemperatureVolumeMode(const FGameplayTag& Tag);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DeathReason_CoreDepleted);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DeathReason_StructureDepleted);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DeathReason_EnergyDepleted);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffType_ArmorCorrosion);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffType_InsulationCorrosion);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffType_Cold);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffType_Overheat);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffType_Slow);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffType_SpeedUp);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffMode_Growing);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BuffMode_Fixed);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(CoreEquipment_Defense);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(CoreEquipment_Attack);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(CoreEquipment_Pet);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(CoreEquipment_Radar);

	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TemperatureVolume_Growing);
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TemperatureVolume_Fixed);
}
