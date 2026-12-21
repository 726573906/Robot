#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "NPCWorldSubsystem.generated.h"

class UNPCWorldStateComponent;

UCLASS()
class ROBOT_API UNPCWorldSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void RegisterNPC(UNPCWorldStateComponent* Component);
	void UnregisterNPC(UNPCWorldStateComponent* Component);
	bool SaveNPCState(UNPCWorldStateComponent* Component);

protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) override;

private:
	void BindServer(FSubsystemCollectionBase& Collection);
	void InitializeNPC(UNPCWorldStateComponent* Component);
	void InitializeRegisteredNPCs();
	void CompletePendingLoads(bool bSucceeded);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerAutoSave(const FUniqueNetIdRepl& UserId);
	void MarkWorldDirty();

	TMap<FString, TWeakObjectPtr<UNPCWorldStateComponent>> RegisteredNPCs;
	TSet<FString> SavingNPCIds;
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	bool bWorldLoadInProgress = false;
	bool bWorldSaveReady = false;
	bool bWorldDirty = false;
};
