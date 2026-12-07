
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "BuildingDataAsset.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UBuildingDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.BuildingConfig"))
	TObjectPtr<UDataTable> BuildingDataTable;
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.ItemConfig"))
	TObjectPtr<UDataTable> ItemDataTable;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="SaveGame", meta=(ClampMin="0.0"))
	float AutoSaveIntervalSeconds = 60.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="SaveGame", meta=(ClampMin="0.1"))
	float AutoSaveRetryDelaySeconds = 5.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="SaveGame", meta=(ClampMin="0"))
	int32 TransactionSaveRetryCount = 3;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="SaveGame", meta=(ClampMin="0.0"))
	float TransactionSaveRetryDelaySeconds = 0.5f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="SaveGame", meta=(ClampMin="0.1"))
	float TransactionRecoveryRetryIntervalSeconds = 5.0f;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(TEXT("RobotBuildingDataAsset"), TEXT("RobotBuildingDataAsset"));
	}
};
