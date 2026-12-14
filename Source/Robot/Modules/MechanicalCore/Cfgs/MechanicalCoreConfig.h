
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Robot/Core/Character/AbilitySystem/Actor/ProjectileBase.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemTypes.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeSystemTags.h"
#include "UObject/Object.h"
#include "MechanicalCoreConfig.generated.h"

/** 核心攻击子弹的通道、生命、速度和表现参数。 */
USTRUCT(BlueprintType)
struct FMechanicalCoreProjectileConfig
{
	GENERATED_BODY()

	/** 未配置时沿用主动技能的 ProjectileClass。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TSubclassOf<AProjectileBase> ProjectileClass;
	/** 子弹自身可承受的碰撞伤害；降为 0 时销毁。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0001"))
	float Health = 1.0f;
	/** 子弹伤害相对核心当前输出功率的倍率。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float DamageMultiplier = 1.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float Speed = 3000.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.01"))
	float LifeTime = 5.0f;
	/** 核心子弹自身的对象通道。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TEnumAsByte<ECollisionChannel> ProjectileCollisionChannel = ECC_GameTraceChannel1;
	/** 被核心子弹识别为核心目标的通道。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TEnumAsByte<ECollisionChannel> CoreCollisionChannel = ECC_GameTraceChannel2;
	/** 命中后仅销毁核心子弹、不进行伤害结算的通道。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TEnumAsByte<ECollisionChannel> ProjectileDestroyCollisionChannel = ECC_WorldStatic;
	/** 被核心子弹识别为普通可伤害目标的通道。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TEnumAsByte<ECollisionChannel> DamageCollisionChannel = ECC_GameTraceChannel3;
	/** 命中普通目标后是否由核心子弹销毁目标；默认只造成伤害并销毁自身。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	bool bDestroyTargetOnHit = false;
};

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

	/** 核心攻击子弹；未配置时使用对应主动技能的子弹类。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FMechanicalCoreProjectileConfig Projectile;

	/** 宠物核心（EquipmentType=Pet）引用的宠物配置 ID；由独立 Pet 模块按主动技能键召唤。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString PetId;

};
