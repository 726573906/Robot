#pragma once

#include "CoreMinimal.h"
#include "BuildingRepairData.generated.h"

/** 单种建筑维修道具在一次维修任务中的预计算贡献。 */
USTRUCT(BlueprintType)
struct FBuildingRepairItemData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FString ItemId;
	UPROPERTY(BlueprintReadOnly)
	int64 Count = 0;
	UPROPERTY(BlueprintReadOnly)
	float RestoreHealth = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	int64 RepairSeconds = 0;
};

/** 建筑当前维修任务状态；道具提交后持久化，计时结束才结算血量。 */
USTRUCT(BlueprintType)
struct FBuildingRepairData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	bool bRepairing = false;
	UPROPERTY(BlueprintReadOnly)
	int64 StartUnixSeconds = 0;
	UPROPERTY(BlueprintReadOnly)
	int64 FinishUnixSeconds = 0;
	UPROPERTY(BlueprintReadOnly)
	float PendingRestoreHealth = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	TArray<FBuildingRepairItemData> Items;

	bool IsActive() const
	{
		return bRepairing && FinishUnixSeconds > StartUnixSeconds && PendingRestoreHealth > 0.0f;
	}

	void Reset()
	{
		bRepairing = false;
		StartUnixSeconds = 0;
		FinishUnixSeconds = 0;
		PendingRestoreHealth = 0.0f;
		Items.Reset();
	}
};

/** 玩家提交给建筑维修入口的背包槽位和数量。 */
USTRUCT(BlueprintType)
struct FBuildingRepairItemRequest
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite)
	int32 InventorySlot = INDEX_NONE;
	UPROPERTY(BlueprintReadWrite, meta=(ClampMin="1"))
	int64 Count = 1;
};
