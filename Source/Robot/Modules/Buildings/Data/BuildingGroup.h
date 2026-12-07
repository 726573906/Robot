
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "BuildingGroup.generated.h"

class UBuildingItem;
/**
 * 
 */
USTRUCT(BlueprintType)
struct FBuildingGroup
{
	GENERATED_BODY()
	UPROPERTY()
	TObjectPtr<UBuildingItem> BuildingItem = nullptr;
	UPROPERTY()
	TMap<FString, TObjectPtr<UBuildingItem>> ChildrenItems;
};
