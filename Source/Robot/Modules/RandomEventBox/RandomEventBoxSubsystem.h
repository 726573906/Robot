#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Cfgs/RandomEventBoxConfig.h"
#include "Robot/Modules/Chest/Data/TreasureChestData.h"
#include "SaveGame/RandomEventBoxSaveGame.h"
#include "RandomEventBoxSubsystem.generated.h"

class ARandomEventBox;
class ARandomEventDropActor;
class ARobotPlayerState;
class URandomEventBoxConfigDataAsset;

/** 管理随机事件盒子的世界级冷却、掉落生命周期和共享奖励状态。 */
UCLASS()
class ROBOT_API URandomEventBoxSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void RegisterEventBox(ARandomEventBox* EventBox);
	void UnregisterEventBox(ARandomEventBox* EventBox);
	bool Server_PlayerEnteredEventBox(ARandomEventBox* EventBox, ARobotPlayerState* PlayerState);

	URandomEventBoxConfigDataAsset* GetConfigDataAsset();

protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) override;

private:
	void BindServer(FSubsystemCollectionBase& Collection);
	UFUNCTION() void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION() void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION() void OnServerAutoSave(const FUniqueNetIdRepl& UserId);
	void MarkWorldDirty();
	void CompletePendingLoads(bool bSucceeded);
	void InitializeRegisteredBoxes();
	void InitializeEventBox(ARandomEventBox* EventBox);
	void TickDrops();

	bool GetConfig(const ARandomEventBox* EventBox, FRandomEventBoxConfig& OutConfig) const;
	bool BuildRewardData(const FRandomEventBoxConfig& Config, const FString& DropId,
		FTreasureChestData& OutData) const;
	bool GetWorldGameTime(double& OutGameTime, double& OutDaySeconds) const;
	bool SpawnDrop(ARandomEventBox* EventBox, const FRandomEventBoxConfig& Config,
		FRandomEventBoxWorldState& State, bool bRestoreAsLanded);
	bool CleanupDrop(const FString& BoxId, FRandomEventBoxWorldState& State);
	void SaveWorldState();
	static FString MakeDropId(const FString& BoxId);

	TMap<FString, TWeakObjectPtr<ARandomEventBox>> RegisteredBoxes;
	TMap<FString, TWeakObjectPtr<ARandomEventDropActor>> ActiveDrops;
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	FTimerHandle DropTickTimer;
	bool bWorldLoadInProgress = false;
	bool bWorldSaveReady = false;
	bool bWorldDirty = false;
	/** 同一世界槽位只允许一笔在飞写入；后续变更由回调结束后按脏标记补写。 */
	bool bWorldSaveInFlight = false;
	/** 在飞写入期间退出的玩家，等该写入结束后统一收到完成通知。 */
	TArray<FRobotWriteSaveCallback> PendingWorldSaveCallbacks;
};
