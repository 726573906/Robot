
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemTypes.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeSystemTags.h"
#include "UObject/Object.h"
#include "MechanicalCoreConfig.generated.h"

/** 单项核心属性的维修材料配置。 */
USTRUCT(BlueprintType)
struct FMechanicalCoreAttributeRepairConfig
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString MaterialItemId;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0001"))
	float RestorePerItem = 1.0f;

	bool IsValid() const
	{
		return !MaterialItemId.IsEmpty() && FMath::IsFinite(RestorePerItem) && RestorePerItem > 0.0f;
	}
};

/** 机械核心 DataTable 行配置；物品 ID、配置行名和 Id 必须一致。 */
USTRUCT(BlueprintType)
struct FMechanicalCoreConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(Categories="Robot.Core.Equipment"))
	FGameplayTag EquipmentType = RobotAttributeSystemTags::CoreEquipment_Defense;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(Categories="XAttrKey", ClampMin="0.0"))
	TMap<FGameplayTag, float> Attributes;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0001"))
	float DamageShareWeight = 1.0f;
	/** 装备后的负重；核心从背包移除后由核心系统继续计入总负重。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float Weight = 0.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(Categories="XAttrKey"))
	TMap<FGameplayTag, FMechanicalCoreAttributeRepairConfig> AttributeRepairs;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(Categories="DamageType"))
	FGameplayTagContainer DamageTypes;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	float AttackTemperatureDelta = 0.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float SkillEnergyCost = 0.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(Categories="Robot.Buff.Type"))
	TMap<FGameplayTag, int32> BuffResistanceLevels;

	/** 一个核心只配置一个主动技能；为空表示该核心没有主动技能。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString SkillId;
	
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FSoftClassPath CoreActor;

	/** 宠物核心（EquipmentType=Pet）引用的宠物配置 ID；由独立 Pet 模块按主动技能键召唤。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString PetId;

};
