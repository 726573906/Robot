
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemTypes.h"
#include "UObject/Object.h"
#include "SkillGameplayAbilityData.generated.h"

/** 单个技能的投射物、消耗、伤害类型和表现配置。 */
USTRUCT(BlueprintType)
struct FSkillGameplayAbilityData
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, Category = "Config")
	TSubclassOf<class AProjectileBase> ProjectileClass;

	UPROPERTY(EditDefaultsOnly, Category = "Config")
	float SkillCost = 0;
	UPROPERTY(EditDefaultsOnly, Category = "Config")
	float SkillCD = 0;
	UPROPERTY(EditDefaultsOnly, Category = "Config", meta=(Categories="DamageType"))
	FGameplayTagContainer DamageTypes;
	UPROPERTY(EditDefaultsOnly, Category = "Config")
	float TemperatureDelta = 0.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Config")
	UAnimMontage* AttachMontage = nullptr;
};
