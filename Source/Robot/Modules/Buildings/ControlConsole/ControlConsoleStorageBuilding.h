#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "ControlConsoleStorageBuilding.generated.h"

UCLASS(Blueprintable)
class ROBOT_API AControlConsoleStorageBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="ControlConsole|Storage", meta=(ClampMin="1"))
	int32 StorageSlotCount = 20;
	virtual bool CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
		const ABaseBuilding* ParentBuilding, FString& OutReason) const override;
	virtual FControlConsoleBuildingData GetInitialControlConsoleData() const override;
	UFUNCTION(BlueprintPure, Category="ControlConsole|Storage")
	int32 GetStoredSlotCount() const;
};
