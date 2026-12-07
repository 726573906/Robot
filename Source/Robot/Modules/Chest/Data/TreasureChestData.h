
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/ItemDatas.h"
#include "UObject/Object.h"
#include "TreasureChestData.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FTreasureChestData : public FItemDatas
{
	GENERATED_BODY()

	UPROPERTY()
	FString UniqueId;

	UPROPERTY()
	bool bDepleted = false;
	UPROPERTY()
	bool bOpened = false;
};
