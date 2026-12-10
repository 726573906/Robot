
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Buildings/Data/BuildingData.h"
#include "Robot/Modules/Buildings/Data/BuildingDatas.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "BuildingDataSaveGame.generated.h"

UENUM()
enum class EBuildingTransactionOperation : uint8
{
	Create,
	Remove
};

UENUM()
enum class EBuildingTransactionPhase : uint8
{
	Prepared,
	WorldCommitted,
	InventoryCommitted,
	Cancelled
};

UENUM()
enum class EBuildingRepairTransactionPhase : uint8
{
	Prepared,
	InventoryCommitted,
	WorldCommitted
};

/** 建筑世界存档与玩家背包之间的可恢复事务日志。 */
USTRUCT()
struct FBuildingTransactionJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FString UserId;
	UPROPERTY()
	FBuildingData BuildingData;
	UPROPERTY()
	int32 InventorySlot = INDEX_NONE;
	UPROPERTY()
	int64 ItemDelta = 0;
	UPROPERTY()
	int32 ItemValue = 0;
	UPROPERTY()
	EBuildingTransactionOperation Operation = EBuildingTransactionOperation::Create;
	UPROPERTY()
	EBuildingTransactionPhase Phase = EBuildingTransactionPhase::Prepared;
};

/** 建筑维修与玩家背包之间的可恢复事务日志。 */
USTRUCT()
struct FBuildingRepairTransactionJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FString UserId;
	UPROPERTY()
	FString BuildingUniqueId;
	UPROPERTY()
	FBuildingRepairData OldRepairData;
	UPROPERTY()
	float OldHealth = 0.0f;
	UPROPERTY()
	FBuildingRepairData NewRepairData;
	UPROPERTY()
	TArray<FItemData> OriginalItems;
	UPROPERTY()
	EBuildingRepairTransactionPhase Phase = EBuildingRepairTransactionPhase::Prepared;
};

/**
 *    中央指挥台
 *    能源（电力） -      部件 -  程序核心    编程台  电池组件  散热组件  挖矿机 石油钻机 温度计   机器人装配台  维修舱   机器人（）   液体储罐    精炼炉  运输管道（固体液体）  地热能探测器， 石油探测器， 矿物探测器
 *    存储效率和输出效率   温度-润滑油   腐蚀度（湿度） - 防腐
 *    发电机-电线-电池     
 */
UCLASS()
class ROBOT_API UBuildingDataSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	int64 ServerCreatedUnixTime = 0;
	UPROPERTY()
	int64 AccumulatedServerRunSeconds = 0;
	UPROPERTY()
	TArray<FBuildingDatas> Buildings;
	UPROPERTY()
	TMap<FString, FBuildingTransactionJournal> PendingTransactions;
	/** 尚未完成的建筑维修事务；用于服务器重启后的扣道具/写建筑恢复。 */
	UPROPERTY()
	TMap<FString, FBuildingRepairTransactionJournal> PendingRepairTransactions;
	UPROPERTY()
	TSet<FString> PendingDestroyedBuildingIds;
	/** 曾被玩家收回的系统建筑 Key；后续世界初始化不再自动创建。 */
	UPROPERTY()
	TSet<FString> SuppressedSystemBuildingKeys;
};
