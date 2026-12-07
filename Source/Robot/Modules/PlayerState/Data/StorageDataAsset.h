
#pragma once

#include "CoreMinimal.h"
#include "StorageType.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "StorageDataAsset.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UStorageDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, meta=(MetaClass="/Script/Robot.StorageActor"))
	FSoftClassPath StorageActorClass;
	UPROPERTY(EditDefaultsOnly, meta=(MetaClass="/Script/Robot.DeathDropActor"))
	FSoftClassPath DeathDropActorClass;

public:
	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetStorageDataAssetName());
	}

	FSoftClassPath GetActorClassByType(const int32 Type) const
	{
		if (Type == UStorageType::GetStorageType())
		{
			return StorageActorClass;
		}
		if (Type == UStorageType::GetDeathDropType())
		{
			return DeathDropActorClass;
		}
		return FSoftClassPath();
	}

	static FName GetStorageDataAssetName()
	{
		return TEXT("StorageDataAsset");
	}
};
