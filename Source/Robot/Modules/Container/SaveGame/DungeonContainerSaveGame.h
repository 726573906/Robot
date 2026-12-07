#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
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

UCLASS()
class ROBOT_API UDungeonContainerSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FString, FDungeonRefreshState> DungeonStates;

	virtual bool ValidateSaveData() const override;
};
