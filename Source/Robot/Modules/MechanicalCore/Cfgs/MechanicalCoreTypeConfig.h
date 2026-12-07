
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MechanicalCoreTypeConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FMechanicalCoreTypeConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Type;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText Name;
};
