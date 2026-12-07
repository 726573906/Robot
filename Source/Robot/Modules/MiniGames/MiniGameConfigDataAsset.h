#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "MiniGameConfig.h"
#include "MiniGameConfigDataAsset.generated.h"

/** 四种小游戏的统一配置资产。未配置资产时子系统使用内置安全默认值。 */
UCLASS()
class ROBOT_API UMiniGameConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Slot")
	TArray<FSlotMultiplierConfig> SlotMultipliers;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Keno")
	TArray<FKenoMultiplierConfig> KenoMultipliers;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Stock")
	TArray<FStockStepProbability> StockStepProbabilities;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetMiniGameConfigDataAssetName());
	}

	static FName GetMiniGameConfigDataAssetName()
	{
		return FName("RobotMiniGameConfigDataAsset");
	}
};
