
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "Robot/Modules/Task/BaseTaskComponent.h"
#include "TaskConfigDataAsset.generated.h"

struct FTaskComponentConfig;
/**
 * 
 */
UCLASS()
class ROBOT_API UTaskConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.TaskComponentConfig"))
	TObjectPtr<UDataTable> TaskComponentConfigDataTable;
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.TaskParserConfig"))
	TObjectPtr<UDataTable> TaskParserDataTable;
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.PurificationTaskConfig"))
	TObjectPtr<UDataTable> PurificationConfigDataTable;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetTaskConfigDataAssetName());
	}

	static FName GetTaskConfigDataAssetName()
	{
		return FName("RobotTaskConfigDataAsset");
	}
};
