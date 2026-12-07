#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/IdCount.h"
#include "PurificationTaskConfig.generated.h"

/** 世界共享净化区域配置；PurificationId 与一个净化任务绑定。 */
USTRUCT(BlueprintType)
struct FPurificationTaskConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName PurificationId = NAME_None;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString TaskId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TArray<FIdCount> RequiredItems;
};
