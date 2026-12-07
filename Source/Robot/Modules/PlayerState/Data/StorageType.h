
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "StorageType.generated.h"

/**
 * 
 */
UCLASS(Blueprintable)
class ROBOT_API UStorageType : public UObject
{
	GENERATED_BODY()

	static constexpr int32 DeathDropType = 0;
	static constexpr int32 StorageType = 1;

public:
	static int32 GetDeathDropType()
	{
		return DeathDropType;
	}

	static int32 GetStorageType()
	{
		return StorageType;
	}
};
