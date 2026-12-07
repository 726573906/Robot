#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "CoreBlueprintSaveGame.generated.h"

/** 图纸消耗和个人权限存档之间的可恢复事务。 */
USTRUCT()
struct ROBOT_API FCoreBlueprintTransactionJournal
{
	GENERATED_BODY()

	/** 与背包事务收据共用的唯一 ID。 */
	UPROPERTY()
	FString TransactionId;
	/** 本次学习的图纸道具 ID。 */
	UPROPERTY()
	FString BlueprintItemId;
	/** 图纸所在背包槽。 */
	UPROPERTY()
	int32 InventorySlot = INDEX_NONE;
	/** 图纸实例值。 */
	UPROPERTY()
	int32 ItemValue = 0;
};

/** 玩家个人核心图纸存档；与任何工作台实例解耦。 */
UCLASS()
class ROBOT_API UCoreBlueprintSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	/** 已学习的图纸道具 ID；具体可制作配方由工作台配置映射。 */
	UPROPERTY()
	TSet<FString> UnlockedBlueprintItemIds;
	/** 尚未完成最终提交的图纸学习事务。 */
	UPROPERTY()
	TMap<FString, FCoreBlueprintTransactionJournal> PendingTransactions;

	/** 校验图纸集合和待恢复学习事务。 */
	virtual bool ValidateSaveData() const override;
};
