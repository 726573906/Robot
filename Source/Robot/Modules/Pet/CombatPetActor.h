#pragma once

#include "PetActor.h"
#include "CombatPetActor.generated.h"

class AMonsterCharacter;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnCombatPetFixedSkillUsed, AActor*, TargetActor);

/** 普通宠物子类：保留跟随、事件、无敌和复制，并增加服务器权威固定战斗技能。 */
UCLASS(Blueprintable)
class ROBOT_API ACombatPetActor : public APetActor
{
	GENERATED_BODY()

public:
	ACombatPetActor();

	/** 使用来源宠物核心当前的 PowerOutput 和 DamageTypes 对怪物造成伤害。 */
	bool Server_TryUseFixedSkill(AMonsterCharacter* Target);
	float GetFixedSkillRange() const { return FixedSkillRange; }

	UPROPERTY(BlueprintAssignable, Category="Pet|Combat")
	FOnCombatPetFixedSkillUsed OnFixedSkillUsed;

protected:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pet|Combat", meta=(ClampMin="1.0"))
	float FixedSkillRange = 1000.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Pet|Combat", meta=(ClampMin="0.0"))
	float FixedSkillCooldown = 2.0f;

private:
	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_FixedSkillPresentation(AActor* Target);

	double NextFixedSkillWorldTime = 0.0;
};
