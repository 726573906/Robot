
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "HarvestMessage.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FHarvestMessage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite)
	FString Key;
	UPROPERTY(BlueprintReadWrite)
	FString ResourceInstanceId;
	UPROPERTY(BlueprintReadWrite)
	FString ItemId;
	UPROPERTY(BlueprintReadWrite)
	int64 Count = 0;
};
