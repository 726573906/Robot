
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "Robot/Modules/MechanicalCore/Cfgs/MechanicalCoreConfig.h"
#include "MechanicalCoreConfigDataAsset.generated.h"

class URobotGameplayAbility;

/** 机械核心物品配置、技能 ID 映射的项目数据入口。 */
UCLASS()
class ROBOT_API UMechanicalCoreConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 机械核心道具配置表；行名必须与核心道具 ID 完全一致。 */
	UPROPERTY(EditDefaultsOnly, Category="MechanicalCore",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.MechanicalCoreConfig"))
	TObjectPtr<UDataTable> MechanicalCoreConfigs;

	/** 核心技能 ID 到服务器技能类的映射。 */
	UPROPERTY(EditDefaultsOnly, Category="MechanicalCore")
	TMap<FString, FSoftClassPath> SkillAbilityById;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetMechanicalCoreConfigDataAssetName());
	}

	static FName GetMechanicalCoreConfigDataAssetName()
	{
		return FName(TEXT("RobotMechanicalCoreConfigDataAsset"));
	}

	bool GetCoreConfig(const FString& ItemId, FMechanicalCoreConfig& OutConfig) const;
	/** 校验全部核心、每种核心属性维修材料和技能映射。 */
	bool ValidateConfiguration(FString& OutError) const;
	TSubclassOf<URobotGameplayAbility> ResolveSkillAbility(const FString& SkillId) const;
};
