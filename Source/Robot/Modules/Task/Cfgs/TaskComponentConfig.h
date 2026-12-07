
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "TaskComponentConfig.generated.h"

class UBaseTaskComponent;
/**
 * 
 */
USTRUCT(BlueprintType)
struct FTaskComponentConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly)
	FString Key;
	UPROPERTY(EditDefaultsOnly)
	TSubclassOf<UBaseTaskComponent> TaskComponentClass;
	UPROPERTY(EditDefaultsOnly)
	TObjectPtr<UDataTable> TaskDataTable;
};
