#include "RobotAttributeSystemTags.h"

namespace RobotAttributeSystemTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DeathReason_CoreDepleted,
		"Robot.DeathReason.CoreDepleted", "核心值耗尽");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DeathReason_StructureDepleted,
		"Robot.DeathReason.StructureDepleted", "结构值耗尽");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DeathReason_EnergyDepleted,
		"Robot.DeathReason.EnergyDepleted", "能量值耗尽");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffType_ArmorCorrosion,
		"Robot.Buff.Type.ArmorCorrosion", "装甲腐蚀");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffType_InsulationCorrosion,
		"Robot.Buff.Type.InsulationCorrosion", "绝缘腐蚀");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffType_Cold,
		"Robot.Buff.Type.Cold", "寒冷");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffType_Overheat,
		"Robot.Buff.Type.Overheat", "过热");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffType_Slow,
		"Robot.Buff.Type.Slow", "减速");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffType_SpeedUp,
		"Robot.Buff.Type.SpeedUp", "加速");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffMode_Growing,
		"Robot.Buff.Mode.Growing", "随时间提升等级");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BuffMode_Fixed,
		"Robot.Buff.Mode.Fixed", "固定等级");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(CoreEquipment_Defense,
		"Robot.Core.Equipment.Defense", "防御核心");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(CoreEquipment_Attack,
		"Robot.Core.Equipment.Attack", "攻击核心");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(CoreEquipment_Pet,
		"Robot.Core.Equipment.Pet", "宠物核心");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(CoreEquipment_Radar,
		"Robot.Core.Equipment.Radar", "雷达核心");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(TemperatureVolume_Growing,
		"Robot.Temperature.Volume.Growing", "随时间提升温度等级");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(TemperatureVolume_Fixed,
		"Robot.Temperature.Volume.Fixed", "固定温度");

	bool IsDeathReason(const FGameplayTag& Tag)
	{
		return Tag == DeathReason_CoreDepleted || Tag == DeathReason_StructureDepleted
			|| Tag == DeathReason_EnergyDepleted;
	}

	bool IsBuffType(const FGameplayTag& Tag)
	{
		return Tag == BuffType_ArmorCorrosion || Tag == BuffType_InsulationCorrosion
			|| Tag == BuffType_Cold || Tag == BuffType_Overheat || Tag == BuffType_Slow
			|| Tag == BuffType_SpeedUp;
	}

	bool IsBuffMode(const FGameplayTag& Tag)
	{
		return Tag == BuffMode_Growing || Tag == BuffMode_Fixed;
	}

	bool IsCoreEquipmentType(const FGameplayTag& Tag)
	{
		return Tag == CoreEquipment_Defense || Tag == CoreEquipment_Attack
			|| Tag == CoreEquipment_Pet || Tag == CoreEquipment_Radar;
	}

	bool IsTemperatureVolumeMode(const FGameplayTag& Tag)
	{
		return Tag == TemperatureVolume_Growing || Tag == TemperatureVolume_Fixed;
	}
}
