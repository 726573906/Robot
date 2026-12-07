#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "WorldBuildingConfig.generated.h"

/** 场景中的系统建筑初始配置；Key 是跨版本稳定的世界建筑标识。 */
USTRUCT(BlueprintType)
struct ROBOT_API FWorldBuildingConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Key;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString BuildingId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FTransform Transform = FTransform::Identity;

	bool IsValid() const
	{
		return !Key.IsEmpty() && !BuildingId.IsEmpty() && !Transform.ContainsNaN()
			&& Transform.GetRotation().IsNormalized() && Transform.GetScale3D().Equals(FVector::OneVector, 0.01f);
	}
};
