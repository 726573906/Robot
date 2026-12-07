
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Items/Data/IdCount.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/TalentTree/TalentTreeTypes.h"
#include "TalentTreeSaveGame.generated.h"

/** 单次天赋升级跨天赋与背包存档的可恢复事务日志。 */
USTRUCT()
struct ROBOT_API FTalentTreeTransactionJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FGameplayTag Node;
	UPROPERTY()
	int32 RequestId = 0;
	UPROPERTY()
	int32 TargetLevel = 0;
	UPROPERTY()
	TArray<FIdCount> Costs;
	UPROPERTY()
	ETalentTreeTransactionPhase Phase = ETalentTreeTransactionPhase::Prepared;
};

/** 玩家天赋权限存档；只保存当前 Node/Level 和可恢复的道具扣除事务。 */
UCLASS()
class ROBOT_API UTalentTreeSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	FRobotTalentPermissionPool PermissionPool;
	UPROPERTY()
	TMap<FGameplayTag, float> XAttribute;

	UPROPERTY()
	TMap<FString, FTalentTreeTransactionJournal> PendingTransactions;

	UPROPERTY()
	TArray<FItemData> PendingDeathDropItems;

	UPROPERTY()
	bool bDeathResetPending = false;

	UPROPERTY()
	FString PendingDeathTransactionId;

	UPROPERTY()
	FString FinalizedDeathTransactionId;
};

