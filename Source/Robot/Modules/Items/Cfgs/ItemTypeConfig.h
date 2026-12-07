
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ItemTypeConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FItemTypeConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText Name;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Page = 0;
};
