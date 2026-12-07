#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "WorldBuildingConfig.h"
#include "WorldBuildingConfigDataAsset.generated.h"

UCLASS()
class ROBOT_API UWorldBuildingConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category="WorldBuilding",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.WorldBuildingConfig"))
	TObjectPtr<UDataTable> ConfigTable;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetDataAssetName());
	}
	static FName GetDataAssetName() { return FName(TEXT("RobotWorldBuildingConfigDataAsset")); }

	void GetConfigs(TArray<FWorldBuildingConfig>& OutConfigs) const;
	bool ValidateConfiguration(FString& OutError) const;
};
