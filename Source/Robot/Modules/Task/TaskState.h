
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "TaskState.generated.h"

/**
 * 
 */
UENUM(BlueprintType)

enum class ETaskState:uint8
{
	UnTaken = 0 UMETA(DisplayName = "未接取"),
	Progressing = 1 UMETA(DisplayName = "进行中"),
	PreCompleted = 2 UMETA(DisplayName = "预完成"),
	Completed = 3 UMETA(DisplayName = "已完成/已领奖"),
	Expired = 4 UMETA(DisplayName = "已过期"),
};
