
#pragma once

#include "Robot/Core/Character/Attribute/AttributeContainer.h"
#include "PlayerBaseAttributeContainer.generated.h"

/** 玩家基础属性根节点；稳定 Key 为 100。 */
UCLASS(BlueprintType)
class ROBOT_API UPlayerBaseAttributeContainer : public UAttributeContainer
{
	GENERATED_BODY()

public:
	UPlayerBaseAttributeContainer();
};
