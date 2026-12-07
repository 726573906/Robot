#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Buildings/Mining/MiningTypes.h"
#include "MiningSaveGame.generated.h"

/** 世界内矿机生产状态存档；不与玩家个人存档绑定。 */
UCLASS()
class ROBOT_API UMiningSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	/** 建筑唯一 ID 到矿机生产状态的映射。 */
	UPROPERTY()
	TMap<FString, FMiningBuildingState> Buildings;
	/** 尚未完成最终提交的矿物领取事务。 */
	UPROPERTY()
	TMap<FString, FMiningClaimJournal> PendingClaims;
	/** 建筑已经拆除或摧毁，但仍需等待领取事务收尾的矿机 ID。 */
	UPROPERTY()
	TSet<FString> PendingRemovalBuildingIds;

	/** 校验矿机状态、领取日志和延迟删除标记。 */
	virtual bool ValidateSaveData() const override;
};
