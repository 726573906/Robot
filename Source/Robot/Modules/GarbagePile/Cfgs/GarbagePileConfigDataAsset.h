#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "GarbagePileConfig.h"
#include "GarbagePileConfigDataAsset.generated.h"

UCLASS()
class ROBOT_API UGarbagePileConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category="GarbagePile",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.GarbagePileConfig"))
	TObjectPtr<UDataTable> GarbagePileConfigs;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetGarbagePileConfigDataAssetName());
	}
	static FName GetGarbagePileConfigDataAssetName()
	{
		return FName(TEXT("RobotGarbagePileConfigDataAsset"));
	}

	bool GetConfig(const FString& Id, FGarbagePileConfig& OutConfig) const;
	bool ValidateConfiguration(FString& OutError) const;
};
