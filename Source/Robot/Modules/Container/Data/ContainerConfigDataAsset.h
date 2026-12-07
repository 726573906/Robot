#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "../Cfgs/ContainerConfig.h"
#include "ContainerConfigDataAsset.generated.h"

UCLASS()
class ROBOT_API UContainerConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, Category="Container",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.ContainerTemplateConfig"))
	TObjectPtr<UDataTable> ContainerTemplates;
	UPROPERTY(EditDefaultsOnly, Category="Container",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.DungeonConfig"))
	TObjectPtr<UDataTable> Dungeons;
	UPROPERTY(EditDefaultsOnly, Category="Container",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.DungeonContainerConfig"))
	TObjectPtr<UDataTable> DungeonContainers;
	UPROPERTY(EditDefaultsOnly, Category="Container",
		meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.DungeonRefreshTriggerConfig"))
	TObjectPtr<UDataTable> RefreshTriggers;

	static FName GetContainerConfigDataAssetName() { return FName(TEXT("RobotContainerConfigDataAsset")); }
	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetContainerConfigDataAssetName());
	}

	bool GetTemplate(const FString& Id, FContainerTemplateConfig& OutConfig) const;
	bool GetDungeon(const FString& Id, FDungeonConfig& OutConfig) const;
	bool GetDungeonContainer(const FString& Id, FDungeonContainerConfig& OutConfig) const;
	bool GetRefreshTrigger(const FString& Id, FDungeonRefreshTriggerConfig& OutConfig) const;
	bool ValidateConfiguration(FString& OutError) const;
};
