#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameplayTagContainer.h"
#include "AbilitySkillFunctionLibrary.generated.h"

UCLASS()
class ROBOT_API UAbilitySkillFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category="Robot|Skill")
	static bool ReqUseSkill(UObject* TargetObject, const FGameplayTag& SkillTag);
	UFUNCTION(BlueprintPure, Category="Robot|Skill")
	static bool IsOnCooldown(UObject* TargetObject, const FGameplayTag& CooldownTag, bool& bSucceeded);
	UFUNCTION(BlueprintCallable, Category="Robot|Skill")
	static bool ServerSetCooldownEndTime(UObject* TargetObject, const FGameplayTag& CooldownTag, double EndTime);
	UFUNCTION(BlueprintPure, Category="Robot|Skill")
	static float GetCooldownRemaining(UObject* TargetObject, const FGameplayTag& CooldownTag, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Skill")
	static float GetSkillCD(UObject* TargetObject, const FGameplayTag& CooldownTag, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Skill")
	static float GetTotalEnergyCapacity(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintCallable, Category="Robot|Skill")
	static bool ServerSetTotalEnergyCapacity(UObject* TargetObject, float EnergyCapacity);
};
