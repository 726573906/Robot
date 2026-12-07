
#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "PlayerComponentDataAsset.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UPlayerComponentDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

protected:
	UPROPERTY(EditDefaultsOnly)
	TArray<TSubclassOf<UGameFrameworkComponent>> ComponentClasses;

public:
	TArray<TSubclassOf<UGameFrameworkComponent>> GetComponentClasses() const { return ComponentClasses; }

	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetPlayerComponentDataAssetName());
	}

	static FName GetPlayerComponentDataAssetName()
	{
		return FName("PlayerComponentDataAssetName");
	}
};
