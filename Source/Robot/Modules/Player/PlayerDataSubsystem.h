
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "SaveGame/PlayerDynamicDataSaveGame.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "PlayerDataSubsystem.generated.h"

class ARobotPlayerState;

/** 负责按服务器认证的平台身份读写属性系统运行时快照；角色档案由独立模块保存。 */
UCLASS()
class ROBOT_API UPlayerDataSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	void Server_SaveRuntimeData(const FUniqueNetIdRepl& UserId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void Server_QueueRuntimeDataSave(const FUniqueNetIdRepl& UserId);
	void Server_SaveRuntimeDataWithRecoveryReceipt(const FUniqueNetIdRepl& UserId,
		const FString& TransactionId, const FRobotWriteSaveCallback& Callback);
	bool HasAppliedRecoveryItemTransaction(const FUniqueNetIdRepl& UserId,
		const FString& TransactionId) const;
	void RemoveRecoveryItemTransactionReceipt(const FUniqueNetIdRepl& UserId,
		const FString& TransactionId);
	bool IsRuntimeDataLoaded(const FUniqueNetIdRepl& UserId) const;
	void EnsureRuntimeDataLoaded(const FUniqueNetIdRepl& UserId,
		const FRobotWriteSaveCallback& Callback);
	/** 角色 Pawn 创建完成后重试应用已加载的运行时数据，消除登录回调顺序依赖。 */
	void Server_OnPlayerCharacterActivated(const FUniqueNetIdRepl& UserId);
	void Server_ApplyBuildingAttributeRepair(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		FGameplayTag Attribute, float RestoreAmount, const FRobotWriteSaveCallback& Callback);
	void Server_FinalizeBuildingAttributeRepair(const FUniqueNetIdRepl& UserId,
		const FString& TransactionId);

	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="PlayerData")
	bool Server_CaptureRuntimeData(ARobotPlayerState* PlayerState, FPlayerRuntimeSaveData& OutData);
	virtual bool Server_CaptureRuntimeData_Implementation(ARobotPlayerState* PlayerState, FPlayerRuntimeSaveData& OutData);
	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="PlayerData")
	bool Server_ApplyRuntimeData(ARobotPlayerState* PlayerState, const FPlayerRuntimeSaveData& Data);
	virtual bool Server_ApplyRuntimeData_Implementation(ARobotPlayerState* PlayerState, const FPlayerRuntimeSaveData& Data);
protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	void BindServer(FSubsystemCollectionBase& Collection);
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);

	TSet<FString> RuntimeDataAppliedUsers;
};
