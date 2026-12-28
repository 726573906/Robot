#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "ControlConsoleEnergyBuilding.generated.h"

UCLASS(Blueprintable)
class ROBOT_API AControlConsoleEnergyBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Energy", meta=(ClampMin="0.0"))
	float EnergyCapacity = 1000.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Energy", meta=(ClampMin="0.001"))
	float EnergyPerItem = 100.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Energy")
	FString EnergyItemId;
	virtual bool CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
		const ABaseBuilding* ParentBuilding, FString& OutReason) const override;
	virtual FControlConsoleBuildingData GetInitialControlConsoleData() const override;
};
