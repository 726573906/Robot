
#pragma once

#include "CoreMinimal.h"
#include "MechanicalCoreData.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "MechanicalCoreSaveGame.generated.h"

/** 核心与背包之间可恢复事务的操作方向。 */
UENUM()
enum class EMechanicalCoreTransactionOperation : uint8
{
	Equip,
	Unequip,
	Repair
};

/** 核心跨存档事务已经完成的阶段。 */
UENUM()
enum class EMechanicalCoreTransactionPhase : uint8
{
	Prepared,
	InventoryCommitted
};

/** 单次核心装备、卸下或属性维修操作的幂等事务日志。 */
USTRUCT()
struct FMechanicalCoreTransactionJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FMechanicalCoreData CoreData;
	UPROPERTY()
	TMap<FGameplayTag, float> InventoryAttributeValues;
	UPROPERTY()
	FString InventoryItemId;
	UPROPERTY()
	int64 InventoryItemDelta = 0;
	UPROPERTY()
	int32 InventorySlot = INDEX_NONE;
	UPROPERTY()
	EMechanicalCoreTransactionOperation Operation = EMechanicalCoreTransactionOperation::Equip;
	UPROPERTY()
	EMechanicalCoreTransactionPhase Phase = EMechanicalCoreTransactionPhase::Prepared;
};

/** 玩家已装备机械核心及跨背包/死亡箱事务存档。 */
UCLASS()
class ROBOT_API UMechanicalCoreSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()
public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	TArray<FMechanicalCoreData> EquippedCores;
	UPROPERTY()
	TMap<FString, FMechanicalCoreTransactionJournal> PendingTransactions;
	UPROPERTY()
	int32 PendingDeathDropId = INDEX_NONE;
	UPROPERTY()
	bool bPendingDeathDropUsesWorldSave = false;
};
