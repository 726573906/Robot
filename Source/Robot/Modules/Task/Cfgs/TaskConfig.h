
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MainTaskConfig.h"
#include "TaskConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FTaskConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString TaskId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString TaskType;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText TaskDesc;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText TaskName;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Rewards;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	ETaskCategory Category = ETaskCategory::Undefined;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 TargetCount = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Data1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Data2;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Data3;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName TaskGroupId = NAME_None;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName NPCGroupId = NAME_None;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName SeasonId = NAME_None;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 Stage = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString PrerequisiteTaskId;
};
