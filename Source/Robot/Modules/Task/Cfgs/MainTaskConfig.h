
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MainTaskConfig.generated.h"

UENUM(BlueprintType)
enum class ETaskCategory : uint8
{
	Undefined UMETA(DisplayName="未定义"),
	Daily UMETA(DisplayName="每日任务"),
	Main UMETA(DisplayName="主线任务"),
	Purification UMETA(DisplayName="净化任务"),
	Achievement UMETA(DisplayName="成就任务"),
	EasterEgg UMETA(DisplayName="彩蛋任务")
};

/**
 * 
 */
USTRUCT(BlueprintType)
struct FMainTaskConfig : public FTableRowBase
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
	/** NPC/主线所属任务组。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName TaskGroupId = NAME_None;
	/** 每日任务提供者分组。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName NPCGroupId = NAME_None;
	/** 每日任务季节；None 表示所有季节。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName SeasonId = NAME_None;
	/** 主线组内阶段，阶段较小者优先出现。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 Stage = 0;
	/** 主线前置任务；为空表示组内起始任务。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString PrerequisiteTaskId;
};
