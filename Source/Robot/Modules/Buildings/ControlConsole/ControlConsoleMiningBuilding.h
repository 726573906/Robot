#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "ControlConsoleMiningBuilding.generated.h"

UCLASS(Blueprintable)
class ROBOT_API AControlConsoleMiningBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Mining")
	FString ProductionItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Mining", meta=(ClampMin="1"))
	int64 ProductionCountPerCycle = 1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Mining", meta=(ClampMin="0.1"))
	float ProductionIntervalSeconds = 10.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Mining", meta=(ClampMin="0.0"))
	float EnergyCostPerCycle = 1.0f;
	virtual bool CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
		const ABaseBuilding* ParentBuilding, FString& OutReason) const override;
	virtual FControlConsoleBuildingData GetInitialControlConsoleData() const override;
};
