
#pragma once

#include "CoreMinimal.h"
#include "BuildingData.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "UObject/Object.h"
#include "BuildingDatas.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FBuildingDatas
{
	GENERATED_BODY()
	UPROPERTY()
	FBuildingData Building;
	UPROPERTY()
	TArray<FBuildingData> Children;
};
