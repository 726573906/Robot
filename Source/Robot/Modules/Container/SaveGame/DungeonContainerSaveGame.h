#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Chest/Data/TreasureChestSaveGame.h"
#include "DungeonContainerSaveGame.generated.h"

USTRUCT()
struct ROBOT_API FDungeonRefreshState
{
	GENERATED_BODY()

	UPROPERTY()
	int64 LastRefreshDay = 0;
	UPROPERTY()
	bool bRefreshPending = false;
	UPROPERTY()
	TSet<FString> PendingContainerIds;
	/** 每个副本容器最近一次完成刷新判定的游戏日。 */
	UPROPERTY()
	TMap<FString, int64> ContainerRefreshDays;
};

/** 已确定随机结果、等待宝箱存档与副本状态共同提交的刷新日志。 */
USTRUCT()
struct ROBOT_API FDungeonContainerRefreshJournal
{
	GENERATED_BODY()
	UPROPERTY()
	FString DungeonId;
	UPROPERTY()
	FString ContainerId;
	UPROPERTY()
	int64 Day = 0;
	UPROPERTY()
	bool bReplaceChestData = false;
	UPROPERTY()
	FTreasureChestData ChestData;
};

UCLASS()
class ROBOT_API UDungeonContainerSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FString, FDungeonRefreshState> DungeonStates;
	UPROPERTY()
	TMap<FString, FDungeonContainerRefreshJournal> PendingContainerRefreshes;

	virtual bool ValidateSaveData() const override;
};
