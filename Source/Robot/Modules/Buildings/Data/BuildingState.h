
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

/** 建筑耐久对应的表现状态。 */
UENUM(BlueprintType)
enum class EBuildingHealthState : uint8
{
	Normal = 0 UMETA(DisplayName = "正常"),
	Broken = 1 UMETA(DisplayName = "破碎"),
	Damaged = 2 UMETA(DisplayName = "损坏"),
};
