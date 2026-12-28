#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "MechanismTypes.h"
#include "GameMechanismSubsystem.generated.h"

class AGameMechanismBase;
class UMechanismSaveGame;

/**
 * 世界机关存档服务。
 * 机关状态只在世界进入时读取一次，运行期间由 Actor 内存状态驱动；状态变化只更新内存
 * SaveGame 对象并标记脏数据，由统一保存链路落盘，避免每次触发都阻塞游戏线程。
 */
UCLASS()
class ROBOT_API UGameMechanismSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void RegisterMechanism(AGameMechanismBase* Mechanism);
	void UnregisterMechanism(AGameMechanismBase* Mechanism);
	void Server_RecordMechanismState(AGameMechanismBase* Mechanism, EGameMechanismState NewState);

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

	void InitializeRegisteredMechanisms();
	void CompletePendingLoads(bool bSucceeded);
	void MarkWorldDirty();
	void SaveWorldState();

	TMap<FString, TWeakObjectPtr<AGameMechanismBase>> RegisteredMechanisms;
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	TArray<FRobotWriteSaveCallback> PendingWorldSaveCallbacks;

	bool bWorldLoadInProgress = false;
	bool bWorldSaveReady = false;
	bool bWorldDirty = false;
	bool bWorldSaveInFlight = false;
};