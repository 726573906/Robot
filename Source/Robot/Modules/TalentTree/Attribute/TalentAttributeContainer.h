
#pragma once

#include "Robot/Core/Character/Attribute/AttributeContainer.h"
#include "TalentAttributeContainer.generated.h"

/** 天赋属性节点；稳定 Key 为 201。 */
UCLASS(BlueprintType)
class ROBOT_API UTalentAttributeContainer : public UAttributeContainer
{
	GENERATED_BODY()

public:
	UTalentAttributeContainer();
};
