
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "SoundConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FSoundConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FSoftObjectPath Music;
};
