
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "MapConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FMapConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Key;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FSoftObjectPath MapPath;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FVector MapLocation = FVector::ZeroVector;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FVector PlayerStartLocation = FVector::ZeroVector;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FRotator PlayerStartRotation = FRotator::ZeroRotator;
};
