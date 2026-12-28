
#pragma once

#include "CoreMinimal.h"
#include "BuildingState.h"
#include "BuildingRepairData.h"
#include "ControlConsoleData.h"
#include "UObject/Object.h"
#include "BuildingData.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FBuildingData
{
	GENERATED_BODY()

	UPROPERTY()
	FString UniqueId;
	UPROPERTY()
	FString ParentUniqueId;
	UPROPERTY()
	FString ItemId;
	UPROPERTY()
	/** 服务器玩家身份。 */
	FString OwnerUserId;
	/** 系统建筑配置 Key；非系统建筑为空。 */
	UPROPERTY()
	FString SystemBuildingKey;
	UPROPERTY()
	FTransform Transform = FTransform::Identity;
	UPROPERTY()
	int64 BuildStartTime = 0;
	UPROPERTY()
	int64 BuildTime = -1;
	UPROPERTY()
	int64 Duration = 0;
	UPROPERTY()
	EBuildingState State = EBuildingState::Building;
	UPROPERTY()
	float MaxHealth = -1.0f;
	UPROPERTY()
	float CurrentHealth = -1.0f;
	/** 建筑维修中的已提交道具和完成时间。 */
	UPROPERTY()
	FBuildingRepairData RepairData;
	/** 放置前建筑道具的实例值；用于保存矿机耐久等必须随拆除道具带走的状态。 */
	UPROPERTY()
	int32 ItemValue = -1;
	/** 操控台体系运行数据；None 时不影响原有独立建筑。 */
	UPROPERTY()
	FControlConsoleBuildingData ControlConsoleData;
};
