#pragma once
#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Planting/PlantingTypes.h"
#include "PlantingSaveGame.generated.h"

UCLASS()
class ROBOT_API UPlantingSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()
public:
	UPROPERTY() TMap<FString, FPlantingBuildingState> Planters;
	UPROPERTY() TMap<FString, FSeedHybridBuildingState> Hybridizers;
	UPROPERTY() TMap<FString, FPlantingTransactionJournal> PendingTransactions;
	virtual bool ValidateSaveData() const override;
};
