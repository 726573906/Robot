#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "Robot/Modules/Pet/Cfgs/PetConfig.h"
#include "PetConfigDataAsset.generated.h"

/** 宠物和宠物事件两张配置表的主资产入口。 */
UCLASS()
class ROBOT_API UPetConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category="Pet",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.PetConfig"))
	TObjectPtr<UDataTable> PetConfigs;

	UPROPERTY(EditDefaultsOnly, Category="Pet",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.PetEventConfig"))
	TObjectPtr<UDataTable> PetEventConfigs;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetPetConfigDataAssetName());
	}

	static FName GetPetConfigDataAssetName()
	{
		return FName(TEXT("RobotPetConfigDataAsset"));
	}

	bool GetPetConfig(const FString& PetId, FPetConfig& OutConfig) const;
	bool GetEventConfig(FName EventId, FPetEventConfig& OutConfig) const;
	bool ValidateConfiguration(FString& OutError) const;
};
