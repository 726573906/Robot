#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "RandomEventBoxSaveGame.generated.h"

/** 一个世界随机事件盒子的冷却、掉落时间和掉落位置。 */
USTRUCT()
struct ROBOT_API FRandomEventBoxWorldState
{
	GENERATED_BODY()

	UPROPERTY()
	FString BoxId;

	/** 最近一次进入触发判定的游戏时间；成功或失败都会更新。 */
	UPROPERTY()
	double LastTriggerGameTime = -1.0;

	/** 当前掉落物生成的游戏时间。 */
	UPROPERTY()
	double DropSpawnGameTime = -1.0;

	UPROPERTY()
	bool bDropActive = false;

	UPROPERTY()
	FTransform DropTransform = FTransform::Identity;
};

UCLASS()
class ROBOT_API URandomEventBoxSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FString, FRandomEventBoxWorldState> Boxes;

	virtual bool ValidateSaveData() const override;
};
