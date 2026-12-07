
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "Robot/Modules/TalentTree/Cfgs/TalentTreeConfig.h"
#include "TalentTreeConfigDataAsset.generated.h"

/** 天赋树配置数据入口；实际配置使用 UDataTable，行结构为 FTalentTreeConfig。 */
UCLASS()
class ROBOT_API UTalentTreeConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category="TalentTree",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.TalentTreeConfig"))
	TObjectPtr<UDataTable> TalentTreeConfigTable;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetTalentTreeConfigDataAssetName());
	}

	static FName GetTalentTreeConfigDataAssetName()
	{
		return FName(TEXT("RobotTalentTreeConfigDataAsset"));
	}

	bool GetConfigByKey(const FString& Key, FTalentTreeConfig& OutConfig) const;
	bool GetConfigByNodeAndLevel(const FGameplayTag& Node, int32 Level, FTalentTreeConfig& OutConfig) const;
	bool GetAllConfigs(TArray<FTalentTreeConfig>& OutConfigs) const;
	bool ValidateConfigTable(FString& OutError) const;
};

