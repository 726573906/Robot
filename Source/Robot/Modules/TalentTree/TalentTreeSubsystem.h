
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/TalentTree/TalentTreeTypes.h"
#include "Robot/Modules/TalentTree/Cfgs/TalentTreeConfig.h"
#include "TalentTreeSubsystem.generated.h"

class UInventoryComponent;
class UTalentTreeConfigDataAsset;
class UTalentTreeSaveGame;
class URobotTalentTreeComponent;
class ARobotPlayerState;
struct FItemData;

/** 天赋树服务器存档、配置查询和升级事务服务。 */
UCLASS()
class ROBOT_API UTalentTreeSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	bool GetTalentConfigByKey(const FString& Key, FTalentTreeConfig& OutConfig) const;
	bool GetTalentConfigByNodeAndLevel(const FGameplayTag& Node, int32 Level, FTalentTreeConfig& OutConfig) const;
	/** 校验天赋树主资产和全部节点等级配置。 */
	bool ValidateTalentConfiguration(FString& OutError) const;
	bool ResolveNextUpgrade(const FRobotTalentPermissionPool& Pool, const FGameplayTag& Node,
		FTalentTreeConfig& OutConfig, int32& OutTargetLevel, ETalentTreeRequestResult& OutFailure) const;
	bool IsNodeUnlocked(const FRobotTalentPermissionPool& Pool, const FGameplayTag& Node) const;
	bool HasUpgradeItems(const UInventoryComponent* Inventory, const FTalentTreeConfig& Config) const;
	static int64 RollTalentItemDropCount(int64 ItemCount, float Probability, FRandomStream& RandomStream);

	ETalentTreeRequestResult Server_BeginTalentUpgrade(const FUniqueNetIdRepl& UserId,
		URobotTalentTreeComponent* Component, const FGameplayTag& Node, int32 RequestId, int32& OutTargetLevel);

	void InitializePlayerComponent(const FUniqueNetIdRepl& UserId);
	void Server_PrepareDeathReset(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void GetPendingDeathDropItems(const FUniqueNetIdRepl& UserId, TArray<FItemData>& OutItems,
		FString& OutDeathTransactionId);
	void FinalizeDeathReset(const FUniqueNetIdRepl& UserId, const FString& DeathTransactionId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void AcknowledgeDeathReset(const FUniqueNetIdRepl& UserId, const FString& DeathTransactionId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());

protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	UTalentTreeConfigDataAsset* GetTalentTreeConfigDataAsset() const;
	void BindServer(FSubsystemCollectionBase& Collection);
	void RecoverPendingTransactions(const FUniqueNetIdRepl& UserId,
		const FRobotWriteSaveCallback& Callback);
	void RecoverNextTransaction(const FUniqueNetIdRepl& UserId,
		const FRobotWriteSaveCallback& Callback);
	void CompleteTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void NotifyClientResult(const FUniqueNetIdRepl& UserId, int32 RequestId,
		const FGameplayTag& Node, int32 Level, ETalentTreeRequestResult Result);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);

	TSet<FString> ActiveTransactions;
};

