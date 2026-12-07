
#pragma once

#include "CoreMinimal.h"
#include "Abilities/GameplayAbility.h"
#include "Data/SkillGameplayAbilityData.h"
#include "RobotGameplayAbility.generated.h"

/** 机器人技能基类：封装技能标签、消耗/冷却及服务器权威投射物生成。 */
UCLASS(Abstract, HideCategories = Input)
class ROBOT_API URobotGameplayAbility : public UGameplayAbility
{
	GENERATED_BODY()
	friend class URobotAbilitySystemComponent;

public:
	URobotGameplayAbility(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	virtual void ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData) override;

	UPROPERTY(EditDefaultsOnly, Category = "Config")
	FSkillGameplayAbilityData SkillData;
	virtual FGameplayTag GetTag() const;

	void Server_SpawnRealProjectile(const FVector& StartLocation, const FVector& Direction);
	virtual bool CheckCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, OUT FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;

	virtual void ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) const override;

	virtual bool CheckCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, OUT FGameplayTagContainer* OptionalRelevantTags = nullptr) const override;
	virtual void ApplyCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) const override;
};
