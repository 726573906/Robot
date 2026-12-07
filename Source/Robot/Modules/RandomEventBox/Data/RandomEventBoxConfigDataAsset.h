#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "../Cfgs/RandomEventBoxConfig.h"
#include "RandomEventBoxConfigDataAsset.generated.h"

/** 随机事件盒子配置资产；每个世界盒子通过 ConfigId 指向一行配置。 */
UCLASS()
class ROBOT_API URandomEventBoxConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category="RandomEventBox",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.RandomEventBoxConfig"))
	TObjectPtr<UDataTable> EventBoxConfigs;

	static FName GetRandomEventBoxConfigDataAssetName()
	{
		return FName(TEXT("RobotRandomEventBoxConfigDataAsset"));
	}

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetRandomEventBoxConfigDataAssetName());
	}

	bool GetConfig(const FString& Id, FRandomEventBoxConfig& OutConfig) const;
	bool ValidateConfiguration(FString& OutError) const;
};
