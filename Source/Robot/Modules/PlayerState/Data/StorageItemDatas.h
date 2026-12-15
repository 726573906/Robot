
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/ItemDatas.h"
#include "UObject/Object.h"
#include "StorageItemDatas.generated.h"

/** 一个世界储物容器的物品、位置、类型和死亡事务状态。 */
USTRUCT(BlueprintType)
struct FStorageItemDatas : public FItemDatas
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform;
	UPROPERTY()
	int32 Type = 0;
	UPROPERTY()
	int32 ID = 0;
	UPROPERTY()
	FString BuildingUniqueId;
	UPROPERTY()
	bool bOpened = false;
	UPROPERTY()
	bool bPendingDeathInventoryCommit = false;
	UPROPERTY()
	FUniqueNetIdRepl DeathSourceUserId;
	UPROPERTY()
	FString DeathTransactionId;
	/** 建筑回收机的持久化计时状态；普通仓库保持默认值。 */
	UPROPERTY()
	bool bRecyclerActive = false;
	UPROPERTY()
	int64 RecyclerStartUnixSeconds = 0;
	UPROPERTY()
	int64 RecyclerFinishUnixSeconds = 0;
	UPROPERTY()
	int32 RecyclerRandomSeed = 0;
	UPROPERTY()
	bool bRecyclerOutputPending = false;
	/** 垃圾堆配置行 ID 与公共运行状态。 */
	UPROPERTY()
	FString GarbagePileId;
	UPROPERTY()
	int64 GarbageLastEmptyInteractionUnixSeconds = 0;
	UPROPERTY()
	int64 GarbageEggPutUnixSeconds = 0;
	UPROPERTY()
	int32 GarbageEggTriggerCount = 0;
	UPROPERTY()
	bool bGarbageInitialized = false;
	UPROPERTY()
	bool bPendingDeathTalentFinalize = false;
	/** 垃圾堆奖励读条完成后获得领取资格的玩家身份键；取空前持续有效。 */
	UPROPERTY()
	FString RewardReadAuthorizedUserKey;
};
