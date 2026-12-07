#pragma once

#include "CoreMinimal.h"
#include "GameFramework/OnlineReplStructs.h"
#include "MiningTypes.generated.h"

/** 单类矿物的产出、耗时、单次领取和耐久消耗配置。 */
USTRUCT(BlueprintType)
struct ROBOT_API FMineralExtractionRule
{
	GENERATED_BODY()

	/** 矿物类型键。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName MineralType;
	/** 产出的矿物道具 ID。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString ResultItemId;
	/** 产出道具实例值。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 ResultItemValue = 0;
	/** 完成一次生产周期所需秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1"))
	int64 ProductionSeconds = 60;
	/** 每个周期增加的待领取数量。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1"))
	int64 AmountPerCycle = 1;
	/** 单次请求最多领取数量。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1"))
	int64 MaxClaimPerRequest = 10;
	/** 每领取一个道具消耗的耐久。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1"))
	int32 DurabilityCostPerItem = 1;

	bool IsValid() const
	{
		return !MineralType.IsNone() && !ResultItemId.IsEmpty() && ProductionSeconds > 0
			&& AmountPerCycle > 0 && MaxClaimPerRequest > 0 && DurabilityCostPerItem > 0;
	}
};

/** 单个已放置矿机的世界存档状态；时间状态在拆除时删除。 */
USTRUCT()
struct ROBOT_API FMiningBuildingState
{
	GENERATED_BODY()

	/** 建筑唯一 ID。 */
	UPROPERTY()
	FString BuildingUniqueId;
	/** 当前生产的矿物类型。 */
	UPROPERTY()
	FName MineralType;
	/** 最近一次整周期结算的服务器 Unix 时间。 */
	UPROPERTY()
	int64 LastUpdateUnixSeconds = 0;
	/** 已生产但尚未领取的数量。 */
	UPROPERTY()
	int64 PendingOutputCount = 0;
	/** 当前剩余耐久。 */
	UPROPERTY()
	int32 Durability = 0;
};

/** 矿物领取跨矿机世界存档和玩家背包存档的可恢复事务。 */
USTRUCT()
struct ROBOT_API FMiningClaimJournal
{
	GENERATED_BODY()

	/** 与背包事务收据共用的唯一 ID。 */
	UPROPERTY()
	FString TransactionId;
	/** 领取玩家的认证网络 ID。 */
	UPROPERTY()
	FUniqueNetIdRepl UserId;
	/** 产出所属建筑唯一 ID。 */
	UPROPERTY()
	FString BuildingUniqueId;
	/** 领取目标背包槽。 */
	UPROPERTY()
	int32 InventorySlot = INDEX_NONE;
	/** 产出道具 ID。 */
	UPROPERTY()
	FString ResultItemId;
	/** 产出道具实例值。 */
	UPROPERTY()
	int32 ResultItemValue = 0;
	/** 本次领取数量。 */
	UPROPERTY()
	int64 ClaimCount = 0;
	/** 每件产出对应的耐久消耗。 */
	UPROPERTY()
	int32 DurabilityCostPerItem = 0;
	/** 事务开始前的矿机状态，用于失败回滚和重启恢复。 */
	UPROPERTY()
	FMiningBuildingState OriginalState;
};
