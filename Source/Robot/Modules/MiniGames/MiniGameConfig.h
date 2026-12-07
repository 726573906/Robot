#pragma once

#include "CoreMinimal.h"
#include "MiniGameConfig.generated.h"

USTRUCT(BlueprintType)
struct FSlotMultiplierConfig
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	float Multiplier = 0.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Weight = 1;
};

USTRUCT(BlueprintType)
struct FKenoMultiplierConfig
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 MatchCount = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	float Multiplier = 0.0f;
};

USTRUCT(BlueprintType)
struct FStockStepProbability
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Step = 1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Weight = 1;
};
