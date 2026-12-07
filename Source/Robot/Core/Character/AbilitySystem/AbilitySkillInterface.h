
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/Interface.h"
#include "AbilitySkillInterface.generated.h"

UINTERFACE()
class UAbilitySkillInterface : public UInterface
{
	GENERATED_BODY()
};

class ROBOT_API IAbilitySkillInterface
{
	GENERATED_BODY()

public:
	/** 请求按技能 Tag 使用已授予技能。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void Req_UseSkill(FGameplayTag SkillTag);
	/** 检查指定技能 Tag 是否仍在冷却。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	bool IsOnCooldown(FGameplayTag CooldownTag) const;
	/** 由服务器设置指定技能 Tag 的冷却结束时间。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void Server_SetCooldownEndTime(FGameplayTag CooldownTag, double EndTime);
	/** 返回冷却剩余秒数；未冷却或已结束时返回小于等于零。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	float GetCooldownRemaining(FGameplayTag CooldownTag) const;
	/** 返回技能配置的基础冷却秒数。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	float GetSkillCD(FGameplayTag CooldownTag) const;

	/** 返回当前总能量值。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	float GetTotalEnergyCapacity();
	/** 由服务器设置当前总能量值并执行死亡边界检查。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void Server_SetTotalEnergyCapacity(float EnergyCapacity);
};
