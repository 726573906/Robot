#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Data/BuildingRepairData.h"
#include "Data/BuildingState.h"
#include "Data/ControlConsoleData.h"
#include "BuildingFunctionLibrary.generated.h"

UCLASS()
class ROBOT_API UBuildingFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category="Robot|Building") static FString GetUniqueId(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static FString GetParentUniqueId(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static EBuildingState GetBuildingState(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static void GetHealth(UObject* TargetObject, float& OutCurrentHealth, float& OutMaxHealth, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static EBuildingHealthState GetHealthState(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static bool CanRepair(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static bool IsRepairing(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static bool CanInteract(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static FBuildingRepairData GetRepairData(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Building") static FControlConsoleBuildingData GetControlConsoleData(UObject* TargetObject, bool& bSucceeded);
};
