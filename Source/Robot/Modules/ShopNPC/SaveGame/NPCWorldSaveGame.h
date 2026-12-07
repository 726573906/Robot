#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "NPCWorldSaveGame.generated.h"

USTRUCT()
struct FNPCWorldSaveData
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform = FTransform::Identity;

	UPROPERTY()
	bool bActive = true;
};

UCLASS()
class ROBOT_API UNPCWorldSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	TMap<FString, FNPCWorldSaveData> NPCStates;
};
