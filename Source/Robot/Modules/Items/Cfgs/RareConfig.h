
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "RareConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FRareConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText Name;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FSoftObjectPath Icon;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Value = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Weight = 0;
};
