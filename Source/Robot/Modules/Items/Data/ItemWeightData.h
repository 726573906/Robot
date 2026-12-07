
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ItemWeightData.generated.h"

/**
 * 
 */
USTRUCT()
struct FItemWeightData
{
	GENERATED_BODY()
	int32 Weight = 0;
	TArray<FString> ItemIds;
};
