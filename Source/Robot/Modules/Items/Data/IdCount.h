
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "IdCount.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FIdCount
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "IdCount")
	FString Id;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "IdCount")
	int64 Count = 0;
};
