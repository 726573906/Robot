#pragma once

#include "PetAIController.h"
#include "CombatPetAIController.generated.h"

/** 战斗宠物 AI：继承普通跟随逻辑，并自动对范围内最近的存活怪物使用固定技能。 */
UCLASS()
class ROBOT_API ACombatPetAIController : public APetAIController
{
	GENERATED_BODY()

protected:
	virtual void UpdateFollow() override;
};
