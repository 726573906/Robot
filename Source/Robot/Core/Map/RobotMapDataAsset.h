
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "RobotMapDataAsset.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API URobotMapDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, meta=(RowType="/Script/Robot.FMapDataTable"))
	TObjectPtr<UDataTable> MapDataTable;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(TEXT("RobotMapDataAsset"), TEXT("RobotMapDataAsset"));
	}
};
