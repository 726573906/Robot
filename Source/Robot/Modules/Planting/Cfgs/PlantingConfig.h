#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "Robot/Modules/Planting/PlantingTypes.h"
#include "PlantingConfig.generated.h"

UCLASS()
class ROBOT_API UPlantingConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()
public:
	UPROPERTY(EditDefaultsOnly, Category="Planting", meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.PlantingConfig")) TObjectPtr<UDataTable> PlantingConfigs;
	UPROPERTY(EditDefaultsOnly, Category="Planting", meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.SeedHybridConfig")) TObjectPtr<UDataTable> HybridConfigs;
	static FName GetPlantingConfigDataAssetName() { return FName(TEXT("RobotPlantingConfigDataAsset")); }
	virtual FPrimaryAssetId GetPrimaryAssetId() const override { return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetPlantingConfigDataAssetName()); }
	bool GetPlantingById(const FString& Id, FPlantingConfig& Out) const;
	bool GetPlantingBySeed(const FString& SeedId, FPlantingConfig& Out) const;
	bool GetHybridBySeeds(const FString& A, const FString& B, FSeedHybridConfig& Out) const;
	bool ValidateConfiguration(FString& OutError) const;
};
