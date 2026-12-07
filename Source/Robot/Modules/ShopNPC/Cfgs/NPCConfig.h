
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "NPCConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FNPCConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString NPCId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString NPCName;
};
