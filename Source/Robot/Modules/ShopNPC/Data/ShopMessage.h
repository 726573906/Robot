
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ShopMessage.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FShopMessage
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadWrite)
	FString Key;
	UPROPERTY(BlueprintReadWrite)
	int64 Count = 0;
};
