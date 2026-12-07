
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Task/TaskState.h"
#include "UObject/Object.h"
#include "TaskProgress.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FTaskProgress
{
	GENERATED_BODY()
	UPROPERTY()
	FString TaskId;
	UPROPERTY()
	ETaskState State = ETaskState::UnTaken;
	UPROPERTY()
	int32 Progress = 0;
	UPROPERTY()
	int32 LastProgressDay = 0;
	/** 任务由 NPC/系统创建的游戏日；非每日任务可为 0。 */
	UPROPERTY()
	int32 CreatedDay = 0;
};
