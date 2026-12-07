
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "RobotDeathState.generated.h"

UENUM(BlueprintType)
enum class ERobotDeathState : uint8
{
	Alive = 0 UMETA(DisplayName = "活着"),
	DBNO = 1 UMETA(DisplayName = "濒死"),
	Immortal = 2 UMETA(DisplayName = "无敌"),
	Death = 10 UMETA(DisplayName = "死亡"),
};
