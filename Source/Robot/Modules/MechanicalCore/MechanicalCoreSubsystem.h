
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/MechanicalCore/Cfgs/MechanicalCoreConfig.h"
#include "Robot/Modules/MechanicalCore/Data/MechanicalCoreData.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "MechanicalCoreSubsystem.generated.h"

class UMechanicalCoreConfigDataAsset;
class UMechanicalCoreItem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnMechanicalCoreRadarMapVisibilityChanged,
	const FString&, UserKey, bool, bOpen);

USTRUCT()
struct FMechanicalCoreRuntimeCollection
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<UMechanicalCoreItem>> Items;
};

/** 机械核心装备、属性/技能应用、存档及死亡掉落事务子系统。 */
UCLASS()
class ROBOT_API UMechanicalCoreSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	bool Server_EquipCore(const FUniqueNetIdRepl& UserId, const FString& CoreItemId,
		int32 PreferredSlot = INDEX_NONE,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool Server_UnequipCore(const FUniqueNetIdRepl& UserId, int32 SlotIndex,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool HasPendingEquipmentTransactions(const FUniqueNetIdRepl& UserId);
	void ResolvePendingEquipmentTransactions(const FUniqueNetIdRepl& UserId,
		const FRobotWriteSaveCallback& Callback, double DeadlineSeconds = 0.0);
	/** 根据核心独立存档重建运行时核心容器、技能、战斗状态和角色表现。 */
	void RefreshEquippedCoreRuntime(const FUniqueNetIdRepl& UserId,
		bool bRebuildCoreActors = true, bool bResetSelectedCore = true);
	/** 返回当前所有带 PetId 的核心槽位和宠物 ID；每个槽位对应一个宠物实例。 */
	void GetEquippedPetIds(const FUniqueNetIdRepl& UserId, TMap<int32, FString>& OutPetIds) const;
	/** 查询实际运行中的宠物核心槽位，并返回该核心当前是否损坏。 */
	bool GetEquippedPetCoreState(const FUniqueNetIdRepl& UserId, int32 SlotIndex,
		FString& OutPetId, bool& bOutDamaged) const;
	/** 返回宠物核心当前的攻击属性和伤害类型；伤害取该核心当前 PowerOutput。 */
	bool GetPetCoreCombatProfile(const FUniqueNetIdRepl& UserId, int32 SlotIndex,
		FGameplayTagContainer& OutDamageTypes, float& OutDamage) const;
	/** 兼容单宠物查询，返回按槽位排序的首个宠物 ID。 */
	FString GetEquippedPetId(const FUniqueNetIdRepl& UserId) const;
	/** 查询当前运行态是否存在未损坏的雷达核心。 */
	bool HasEquippedRadarCore(const FUniqueNetIdRepl& UserId) const;
	void GetEquippedCoreDropItems(const FUniqueNetIdRepl& UserId, TArray<FItemData>& OutItems);

	/** 雷达地图打开/关闭请求接口；具体地图实现由外部绑定。 */
	UPROPERTY(BlueprintAssignable, Category="MechanicalCore|Radar")
	FOnMechanicalCoreRadarMapVisibilityChanged OnRadarMapVisibilityChanged;

	void BeginDeathTransfer(const FUniqueNetIdRepl& UserId, int32 DeathDropId, bool bUsesWorldSave,
		const FRobotWriteSaveCallback& Callback);
	void CommitDeathTransfer(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void RollbackDeathTransfer(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void RecoverDeathTransfer(const FUniqueNetIdRepl& UserId, bool bDeathDropExists,
		const FRobotWriteSaveCallback& Callback);
	int32 GetPendingDeathDropId(const FUniqueNetIdRepl& UserId);
	bool GetPendingDeathDropUsesWorldSave(const FUniqueNetIdRepl& UserId);

	bool Server_ApplyAttributeDamage(const FUniqueNetIdRepl& UserId, FGameplayTag Attribute,
		float Damage, float& OutAppliedDamage, bool& bOutTemporarilyBlocked);

	static float CalculateWeightedDamageShares(const TArray<float>& CurrentValues,
		const TArray<float>& Weights, float Damage, TArray<float>& OutLosses);
	bool BuildCoreItemRepairPlan(const FItemData& CoreItem, const TArray<FItemData>& AvailableItems,
		bool bRequireFullRepair, FItemData& OutRepairedItem, TMap<FString, int64>& OutMaterialCosts,
		float& OutRestoredAmount) const;
	/** 校验机械核心主资产和每种核心属性的维修材料配置。 */
	bool ValidateCoreConfiguration(FString& OutError) const;
	bool IsCoreRepairInputItem(const FString& ItemId) const;
	bool IsMechanicalCoreItem(const FString& ItemId) const;
	float GetEquippedCoreWeight(const FUniqueNetIdRepl& UserId);
protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
private:
	TSet<FString> ActiveCoreDamageSaves;
	class ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	UMechanicalCoreConfigDataAsset* GetMechanicalCoreConfigDataAsset() const;
	bool ResolveCoreConfig(const FString& ItemId, FMechanicalCoreConfig& OutConfig) const;
	void ProcessTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void CompleteCommittedTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void RecoverNextTransaction(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	bool ApplyJournalToCoreSave(class UMechanicalCoreSaveGame* SaveGame,
		const struct FMechanicalCoreTransactionJournal& Journal) const;
	FString MakeCoreRuntimeKey(int32 SlotIndex) const;
	static TMap<FGameplayTag, float> GetConfiguredAttributes(const FMechanicalCoreConfig& Config);
	static bool NormalizeCoreXAttribute(FMechanicalCoreData& Core, const FMechanicalCoreConfig& Config,
		const TMap<FGameplayTag, float>* ItemAttributes = nullptr);
	void BindServer(FSubsystemCollectionBase& Collection);

	UPROPERTY(Transient)
	TMap<FString, FMechanicalCoreRuntimeCollection> RuntimeCoresByUser;
	TSet<FString> ActiveTransactions;

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);
	UFUNCTION()
	void OnDataAssetsLoaded();
};
