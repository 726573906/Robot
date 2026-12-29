#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "Data/BuildingRepairData.h"
#include "Data/BuildingState.h"
#include "Data/ControlConsoleData.h"
#include "BuildingInteractionInterface.generated.h"

UINTERFACE(BlueprintType)
class UBuildingInteractionInterface : public UInterface
{
	GENERATED_BODY()
};

class ROBOT_API IBuildingInteractionInterface
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") FString Building_GetUniqueId() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") FString Building_GetParentUniqueId() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") EBuildingState Building_GetState() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") float Building_GetMaxHealth() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") float Building_GetCurrentHealth() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") EBuildingHealthState Building_GetHealthState() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") bool Building_CanRepair() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") bool Building_IsRepairing() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") bool Building_CanInteract() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") FBuildingRepairData Building_GetRepairData() const;
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="Building|Interface") FControlConsoleBuildingData Building_GetControlConsoleData() const;
};
