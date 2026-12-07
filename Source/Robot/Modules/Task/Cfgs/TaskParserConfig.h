
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "TaskParserConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FTaskParserConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString TaskType;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(MetaClass="/Script/Robot.BaseTaskParser"))
	FSoftObjectPath ParserClass;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText TaskDesc;
};
