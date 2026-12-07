#pragma once

#include "Robot/Core/Character/AbilitySystem/RobotGameplayAbility.h"
#include "PetSummonAbility.generated.h"

/** 宠物核心内置主动能力；只负责把当前选中核心槽位交给 Pet 模块召唤。 */
UCLASS()
class ROBOT_API URobotPetSummonAbility : public URobotGameplayAbility
{
	GENERATED_BODY()

public:
	virtual FGameplayTag GetTag() const override;
	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle,
		const FGameplayAbilityActorInfo* ActorInfo,
		const FGameplayAbilityActivationInfo ActivationInfo,
		const FGameplayEventData* TriggerEventData) override;
};
