#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "PetSaveGame.generated.h"

/** 玩家独立的宠物事件冷却存档。 */
UCLASS()
class ROBOT_API UPetSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	/** EventId 对应的上次成功触发 Unix 秒时间戳。 */
	UPROPERTY()
	TMap<FName, int64> LastEventTriggerUnixSeconds;

	bool CanTriggerEvent(FName EventId, int64 NowUnixSeconds, float CooldownSeconds) const;
	virtual bool ValidateSaveData() const override;
};
