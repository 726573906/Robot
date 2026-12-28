#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "MechanismTypes.h"
#include "MechanismSaveGame.generated.h"

UCLASS()
class ROBOT_API UMechanismSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	/** 只保存机关的最终开关状态；机关内部临时计数和组合子机关状态不落盘。 */
	UPROPERTY()
	TMap<FString, EGameMechanismState> MechanismStates;

	virtual bool ValidateSaveData() const override;
};