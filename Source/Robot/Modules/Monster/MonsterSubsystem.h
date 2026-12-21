#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "MonsterTypes.h"
#include "SaveGame/MonsterWorldSaveGame.h"
#include "MonsterSubsystem.generated.h"

class AMonsterCharacter;
class AMonsterCorpseActor;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMonsterSpawnStateChanged, FName, SpawnId);

UCLASS()
class ROBOT_API UMonsterSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Spawn")
	bool Server_RefreshAllMonsterSpawns();

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Spawn")
	bool Server_RefreshMonsterSpawn(FName SpawnId);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Spawn")
	bool Server_ForceRespawnMonster(FName SpawnId);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Save")
	bool Server_SaveMonsterWorldState();

	UFUNCTION(BlueprintPure, Category="Monster|Spawn")
	bool IsSpawnActive(FName SpawnId) const;

	UFUNCTION(BlueprintPure, Category="Monster|Spawn")
	float GetRespawnRemainingSeconds(FName SpawnId) const;

	UFUNCTION(BlueprintPure, Category="Monster|Spawn")
	TArray<FMonsterRuntimeSnapshot> GetMonsterSnapshots() const;

	void NotifyMonsterDied(AMonsterCharacter* Monster);
	void NotifyMonsterRemoved(AMonsterCharacter* Monster, EEndPlayReason::Type EndPlayReason);
	void NotifyMonsterAttributesChanged(AMonsterCharacter* Monster);

	UPROPERTY(BlueprintAssignable, Category="Monster|Spawn")
	FMonsterSpawnStateChanged OnMonsterSpawnStateChanged;

protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual bool PrepareDataForUnifiedSave(const FUniqueNetIdRepl& UserId) override;

private:
	void BindServer(FSubsystemCollectionBase& Collection);
	void InitializeConfiguredSpawns();
	void ConfigurePeriodicSave();
	void PeriodicSaveTick();
	void TickRespawns();
	void SpawnConfiguredMonster(const FMonsterSpawnDefinition& Spawn, const FMonsterWorldSaveData* SavedData = nullptr);
	void SpawnConfiguredCorpse(const FMonsterSpawnDefinition& Spawn, const FMonsterWorldSaveData* SavedData);
	bool CleanupMonsterCorpse(FName SpawnId);
	FString MakeRewardChestId(FName SpawnId) const;
	void ScheduleRespawn(const FMonsterSpawnDefinition& Spawn, int64 RespawnUnixSeconds);
	void SaveSnapshotForMonster(AMonsterCharacter* Monster, bool bAlive, int64 NextRespawnUnixSeconds);
	void MarkWorldDirty();
	bool PrepareMonsterWorldState();
	void CompletePendingLoads(bool bSucceeded);
	const FMonsterSpawnDefinition* FindSpawn(FName SpawnId) const;
	const FMonsterDefinition* FindDefinition(FName MonsterId) const;
	const FMonsterWorldSaveData* FindSavedSpawn(FName SpawnId) const;
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerAutoSave(const FUniqueNetIdRepl& UserId);
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) override;

	TMap<FName, TWeakObjectPtr<AMonsterCharacter>> ActiveMonsters;
	TMap<FName, TWeakObjectPtr<AMonsterCharacter>> DeadMonsters;
	TMap<FName, TWeakObjectPtr<AMonsterCorpseActor>> RestoredCorpses;
	TMap<FName, int64> PendingRespawnUnixSeconds;
	TSet<FName> SuppressedRemovalRespawns;
	TMap<FName, FMonsterWorldSaveData> RuntimeSaveData;
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	FTimerHandle RespawnTickTimer;
	/** 保留旧句柄以兼容旧生命周期；自动保存不再由本模块创建定时器。 */
	FTimerHandle PeriodicSaveTimer;
	bool bWorldSaveReady = false;
	bool bWorldLoadInProgress = false;
	bool bWorldDirty = false;
	uint64 WorldDataRevision = 0;
	uint64 AutoSavePreparedWorldRevision = 0;
};

