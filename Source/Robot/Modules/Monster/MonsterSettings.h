#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MonsterTypes.h"
#include "MonsterSettings.generated.h"

UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="Robot Monster System"))
class ROBOT_API UMonsterSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UMonsterSettings();

	static const UMonsterSettings* Get() { return GetDefault<UMonsterSettings>(); }

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Definitions", meta=(TitleProperty="MonsterId"))
	TArray<FMonsterDefinition> MonsterDefinitions;

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Spawns", meta=(TitleProperty="SpawnId"))
	TArray<FMonsterSpawnDefinition> SpawnDefinitions;

	/** Periodic world snapshot interval. Set to 0 to disable periodic saves. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category="Save", meta=(ClampMin="0.0"))
	float WorldSaveIntervalSeconds = 30.0f;

	const FMonsterDefinition* FindMonsterDefinition(FName MonsterId) const;
	bool Validate(FString& OutError) const;
	static bool ValidateMonsterDefinition(const FMonsterDefinition& Definition, FString& OutError);
	static bool ValidateSpawnDefinition(const FMonsterSpawnDefinition& Definition, FString& OutError);
};

