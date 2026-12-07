
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "ShopConfigDataAsset.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UShopConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.NPCConfig"))
	TObjectPtr<UDataTable> NPC;
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.ShopConfig"))
	TObjectPtr<UDataTable> Shop;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetShopConfigDataAssetName());
	}

	static FName GetShopConfigDataAssetName()
	{
		return FName("RobotShopConfigDataAsset");
	}
};
