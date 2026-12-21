#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Cfgs/ContainerConfig.h"
#include "SaveGame/DungeonContainerSaveGame.h"
#include "DungeonContainerSubsystem.generated.h"

struct FItemData;
class ARobotPlayerState;
class UContainerConfigDataAsset;
class UDungeonContainerComponent;

UCLASS()
class ROBOT_API UDungeonContainerSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void RegisterContainer(UDungeonContainerComponent* Container);
	void UnregisterContainer(UDungeonContainerComponent* Container);
	bool Server_EnterRefreshTrigger(const FString& TriggerId, ARobotPlayerState* PlayerState);
	bool Server_EnterDungeon(const FString& DungeonId, ARobotPlayerState* PlayerState);
	bool Server_PrepareContainer(UDungeonContainerComponent* Container);

	UContainerConfigDataAsset* GetContainerConfigDataAsset();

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
	void InitializeRegisteredContainers();
	void InitializeContainer(UDungeonContainerComponent* Container);
	bool GetCurrentDay(int64& OutDay) const;
	bool GetDungeonState(const FString& DungeonId, FDungeonRefreshState*& OutState);
	bool MarkDungeonRefresh(const FString& DungeonId, int64 Day);
	bool BuildRandomItems(const FContainerTemplateConfig& Template, TArray<FItemData>& OutItems) const;
	bool ResolveContainerConfig(const FString& ContainerId, FDungeonContainerConfig& OutConfig) const;
	bool ResolveTemplate(const FString& TemplateId, FContainerTemplateConfig& OutConfig) const;
	void ApplyPendingContainerRefresh(const FString& ContainerId);
	void CompletePendingContainerRefresh(const FString& ContainerId, bool bChestSaved);

	TMap<FString, TWeakObjectPtr<UDungeonContainerComponent>> RegisteredContainers;
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	TSet<FString> ActiveContainerRefreshes;
	bool bWorldLoadInProgress = false;
	bool bWorldSaveReady = false;
	bool bWorldDirty = false;
};
