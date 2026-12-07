
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "BuildingState.generated.h"

/**
 * 
 */
UENUM(BlueprintType)

enum class EBuildingState:uint8
{
	Building = 0 UMETA(DisplayName = "创建中"),
	Complete = 1 UMETA(DisplayName = "创建完成"),
};
