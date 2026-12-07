#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "MonsterWorldSaveGame.generated.h"

USTRUCT()
struct FMonsterWorldSaveData
{
	GENERATED_BODY()

	UPROPERTY()
	FName SpawnId = NAME_None;

	UPROPERTY()
	FName MonsterId = NAME_None;

	UPROPERTY()
	FTransform Transform = FTransform::Identity;

	UPROPERTY()
	bool bAlive = true;

	UPROPERTY()
	int64 NextRespawnUnixSeconds = 0;

	UPROPERTY()
	TMap<FGameplayTag, float> CurrentAttributes;

	/** 怪物死亡期间保留可交互尸体；复活时清理。 */
	UPROPERTY()
	bool bCorpseActive = false;

	UPROPERTY()
	FTransform CorpseTransform = FTransform::Identity;
};

UCLASS()
class ROBOT_API UMonsterWorldSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	TMap<FName, FMonsterWorldSaveData> Spawns;
};

