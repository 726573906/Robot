
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/Object.h"
#include "BuildingConfig.generated.h"

USTRUCT(BlueprintType)
struct FBuildingConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString ContainerId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FBox Bounds;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FBox OccupiedBounds = FBox(FVector(-50.0), FVector(50.0));
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="-1"))
	int32 MaxChildren = -1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 Time = 0;
	/** 建筑专用处理耗时；当前由建筑回收机作为单次回收时间使用。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 RecycleTime = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1.0"))
	float MaxHealth = 100.0f;
	/** 可用于维修本建筑的道具 ID；为空时建筑血量归零后销毁。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Repair")
	TArray<FString> RepairItemIds;
	/** 由建筑类统一接口执行的额外放置规则。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Placement")
	bool bRequireClearWorldPlacement = false;

	/** 陷阱伤害类型；仅由陷阱建筑类读取，其他建筑忽略。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Trap", meta=(Categories="DamageType"))
	FGameplayTag TrapDamageType;
	/** 陷阱每次触发的伤害值；仅由陷阱建筑类读取。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Trap", meta=(ClampMin="0.0"))
	float TrapDamageValue = 10.0f;
	/** 同一目标的触发间隔（秒）；仅由陷阱建筑类读取。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Trap", meta=(ClampMin="0.05"))
	float TrapDamageIntervalSeconds = 1.0f;
	/** 陷阱检测半径（厘米）；仅由陷阱建筑类读取。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Trap", meta=(ClampMin="1.0"))
	float TrapTriggerRadius = 150.0f;
};
