
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/Object.h"
#include "MechanicalCoreData.generated.h"

/** 单个已装备机械核心的稳定存档数据。 */
USTRUCT(BlueprintType)
struct ROBOT_API FMechanicalCoreData
{
	GENERATED_BODY()

	UPROPERTY()
	FString MechanicalCoreCfgId;
	UPROPERTY()
	int32 SlotIndex = INDEX_NONE;
	UPROPERTY()
	TMap<FGameplayTag, float> XAttribute;
};
