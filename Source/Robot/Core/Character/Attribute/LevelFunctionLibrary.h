#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Robot/Modules/Items/Data/IdCount.h"
#include "LevelFunctionLibrary.generated.h"

UCLASS()
class ROBOT_API ULevelFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category="Robot|Level")
	static FString GetSFXKey(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintCallable, Category="Robot|Level")
	static bool ResetSFX(UObject* TargetObject);
	UFUNCTION(BlueprintPure, Category="Robot|Level")
	static int32 GetLevel(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintCallable, Category="Robot|Level")
	static bool SetLevel(UObject* TargetObject, int32 Level, bool bInit = false);
	UFUNCTION(BlueprintPure, Category="Robot|Level")
	static int32 GetNextLevel(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Level")
	static bool IsActivated(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Level")
	static bool IsMax(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Level")
	static TArray<FIdCount> GetNeedItems(UObject* TargetObject, bool& bSucceeded);
};
