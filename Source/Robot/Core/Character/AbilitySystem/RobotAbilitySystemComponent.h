#pragma once

#include "AbilitySkillInterface.h"
#include "AbilitySystemComponent.h"
#include "RobotGameplayAbility.h"
#include "Robot/Core/Character/RobotDeathState.h"
#include "Robot/Core/Character/Attribute/AttributeContainer.h"
#include "Robot/Core/Character/Attribute/AttributeContainerInterface.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemTypes.h"
#include "Robot/Modules/Player/Attribute/PlayerBaseAttributeContainer.h"
#include "Robot/Modules/TalentTree/Attribute/TalentAttributeContainer.h"
#include "Robot/Modules/MechanicalCore/Attribute/MechanicalCoreAttributeContainer.h"
#include "Robot/Modules/MechanicalCore/Cfgs/MechanicalCoreConfig.h"
#include "RobotAbilitySystemComponent.generated.h"

class AActor;
class APlayerState;
class UGameplayAbility;
struct FGameplayAbilityTargetDataHandle;
struct FItemData;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FRobotTemperatureChanged, float, CurrentTemperature, float, StandardTemperature);

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FRobotBuffsChanged);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FRobotDamageSynchronized, const FRobotDamageEvent&, DamageEvent);

USTRUCT()
struct FReplicatedRobotAttribute
{
	GENERATED_BODY()

	UPROPERTY()
	FGameplayTag Attribute;
	UPROPERTY()
	float Value = 0.0f;
};

struct FMechanicalCoreAbilityGrant
{
	FGameplayAbilitySpecHandle Handle;
	FGameplayTag SkillTag;
	int32 ReferenceCount = 0;
	bool bOwnedHandle = false;
};

struct FDeferredRobotDamage
{
	FGameplayTag DamageType;
	float Damage = 0.0f;
	TWeakObjectPtr<AActor> InstigatorActor;
};

struct FDeferredRobotAttributeDamage
{
	FGameplayTag Attribute;
	float Damage = 0.0f;
};

/** 主动复活和队友复活使用的项目级角色配置。 */
USTRUCT(BlueprintType)
struct FRobotReviveConfig
{
	GENERATED_BODY()

	FRobotReviveConfig();

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Attributes",
		meta=(Categories="XAttrKey", ClampMin="0.0"))
	TMap<FGameplayTag, float> ReviveAttributes;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Location")
	bool bUseSpawnPoint = true;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Location")
	bool bAllowDeathLocation = false;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Cost")
	FString RequiredItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Cost", meta=(ClampMin="0"))
	int64 RequiredItemCount = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Cost")
	bool bRequireItemCost = false;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Cost")
	FString CurrencyItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Cost", meta=(ClampMin="0"))
	int64 CurrencyCost = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Cost")
	bool bRequireCurrencyCost = false;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TeammateRevive")
	FString TeammateEnergyItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TeammateRevive", meta=(ClampMin="1"))
	int64 TeammateEnergyItemCount = 1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TeammateRevive", meta=(ClampMin="0.0"))
	float TeammateEnergyPerItem = 100.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TeammateRevive", meta=(ClampMin="1.0"))
	float TeammateReviveDistance = 300.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="NearDeath", meta=(ClampMin="0.1"))
	float NearDeathDurationSeconds = 30.0f;
};

UCLASS()
class ROBOT_API URobotAbilitySystemComponent : public UAbilitySystemComponent, public IAttributeContainerInterface, public IAbilitySkillInterface
{
	GENERATED_BODY()

public:
	URobotAbilitySystemComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void InitAbilityActorInfo(AActor* InOwnerActor, AActor* InAvatarActor) override;

	UAttributeContainer* GetRobotAttributeContainer() { return RobotAttributeContainer; }
	UPlayerBaseAttributeContainer* GetPlayerBaseAttributeContainer() const { return RobotAttributeContainer; }
	UTalentAttributeContainer* GetTalentAttributeContainer() const { return TalentAttributeContainer; }

	UMechanicalCoreListAttributeContainer* GetMechanicalCoreListAttributeContainer() const
	{
		return MechanicalCoreListAttributeContainer;
	}

	/** 当前温度或标准温度变化事件。 */
	UPROPERTY(BlueprintAssignable, Category="Robot|Temperature")
	FRobotTemperatureChanged OnTemperatureChanged;
	/** ActiveBuffs 列表或等级变化事件。 */
	UPROPERTY(BlueprintAssignable, Category="Robot|Buff")
	FRobotBuffsChanged OnBuffsChanged;
	/** 每次权威伤害结算的同步事件。 */
	UPROPERTY(BlueprintAssignable, Category="Robot|Damage")
	FRobotDamageSynchronized OnDamageSynchronized;
	UPROPERTY(EditDefaultsOnly, Category = "Config")
	TSubclassOf<URobotGameplayAbility> SkillAbility = nullptr;
	UPROPERTY(EditDefaultsOnly, Category = "Config")
	TSubclassOf<URobotGameplayAbility> HitEffectAbility = nullptr;
	UPROPERTY(EditDefaultsOnly, Category = "Config")
	TSubclassOf<URobotGameplayAbility> DieAbility = nullptr;
	UPROPERTY(EditDefaultsOnly, Category = "Config|Attributes", meta=(Categories="XAttrKey", ClampMin="0.0"))
	TMap<FGameplayTag, float> XAttribute;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Config|Temperature")
	TArray<FRobotTemperatureLevelConfig> TemperatureLevelOverrides;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Config|Buff", meta=(TitleProperty="BuffId"))
	TArray<FRobotBuffConfig> BuffOverrides;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Config|Energy")
	TMap<FString, float> EnergyRecoveryItemOverrides;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Config|Revive")
	FRobotReviveConfig ReviveConfig;

	virtual void AbilitySpecInputPressed(FGameplayAbilitySpec& Spec) override;
	virtual void AbilitySpecInputReleased(FGameplayAbilitySpec& Spec) override;

	virtual void NotifyAbilityActivated(const FGameplayAbilitySpecHandle Handle, UGameplayAbility* Ability) override;
	virtual void NotifyAbilityFailed(const FGameplayAbilitySpecHandle Handle, UGameplayAbility* Ability, const FGameplayTagContainer& FailureReason) override;
	virtual void NotifyAbilityEnded(FGameplayAbilitySpecHandle Handle, UGameplayAbility* Ability, bool bWasCancelled) override;
	virtual void ApplyAbilityBlockAndCancelTags(const FGameplayTagContainer& AbilityTags, UGameplayAbility* RequestingAbility, bool bEnableBlockTags, const FGameplayTagContainer& BlockTags, bool bExecuteCancelTags, const FGameplayTagContainer& CancelTags) override;
	virtual void HandleChangeAbilityCanBeCanceled(const FGameplayTagContainer& AbilityTags, UGameplayAbility* RequestingAbility, bool bCanBeCanceled) override;

protected:
	UFUNCTION(Client, Unreliable)
	void Client_NotifyAbilityFailed(const UGameplayAbility* Ability, const FGameplayTagContainer& FailureReason);

	void HandleAbilityFailed(const UGameplayAbility* Ability, const FGameplayTagContainer& FailureReason);

protected:
	TArray<FGameplayAbilitySpecHandle> InputPressedSpecHandles;

	TArray<FGameplayAbilitySpecHandle> InputReleasedSpecHandles;

	TArray<FGameplayAbilitySpecHandle> InputHeldSpecHandles;

private:
	UPROPERTY()
	TObjectPtr<UPlayerBaseAttributeContainer> RobotAttributeContainer;
	UPROPERTY()
	TObjectPtr<UTalentAttributeContainer> TalentAttributeContainer;
	UPROPERTY()
	TObjectPtr<UMechanicalCoreListAttributeContainer> MechanicalCoreListAttributeContainer;
	UPROPERTY(ReplicatedUsing=OnRep_Temperature)
	float CurrentTemperature = 20.0f;
	UPROPERTY(ReplicatedUsing=OnRep_Temperature)
	float StandardTemperature = 20.0f;
	float SeasonalStandardTemperature = 20.0f;
	bool bStandardTemperatureReturningToSeason = false;
	float StandardTemperatureReturnRatePerSecond = 0.2f;
	UPROPERTY(ReplicatedUsing=OnRep_ActiveBuffs)
	TArray<FActiveRobotBuff> ActiveBuffs;
	UPROPERTY(ReplicatedUsing=OnRep_LastDamageEvent)
	FRobotDamageEvent LastDamageEvent;
	TSet<int32> BroadcastDamageSequences;
	UPROPERTY(Transient)
	TMap<FName, FRobotTemperatureSourceState> TemperatureSources;
	UPROPERTY(Replicated)
	float NearDeathEndServerTime = 0.0f;
	FTimerHandle NearDeathTimer;
	TMap<FString, FReplicatedMechanicalCoreState> MechanicalCoreCombatStates;
	TMap<FString, TMap<FGameplayTag, int32>> MechanicalCoreResistanceStates;
	TMap<FString, FMechanicalCoreProjectileConfig> MechanicalCoreProjectileConfigs;
	FTimerHandle AttributeTickTimer;
	float BaseMoveSpeedWithoutBuff = 0.0f;
	int32 DamageSequence = 0;
	TArray<FDeferredRobotDamage> DeferredDamageQueue;
	TArray<FDeferredRobotAttributeDamage> DeferredAttributeDamageQueue;
	FTimerHandle DeferredDamageRetryTimer;
	/** 服务器权威的玩家基础层当前属性快照，不包含天赋或核心。 */
	UPROPERTY(ReplicatedUsing=OnRep_CurrentAttributes)
	TArray<FReplicatedRobotAttribute> ReplicatedCurrentAttributes;
	/** 根容器递归累加后的总属性快照，供客户端只读查询。 */
	UPROPERTY(ReplicatedUsing=OnRep_TotalAttributes)
	TArray<FReplicatedRobotAttribute> ReplicatedTotalAttributes;
	bool bVitalAttributesInitialized = false;
	bool bManualRevivePending = false;
	FTimerHandle ManualReviveRetryTimer;
	bool bManualReviveCostAlreadyPaid = false;
	FString ManualReviveTransactionId;
	UPROPERTY(Replicated)
	bool bTeammateRevivePending = false;
	bool bEnergyRecoveryPending = false;
	bool bSuppressAutomaticDeathEvaluation = false;
	/** 将 ASC 的死亡状态应用到当前角色健康组件、移动和碰撞表现。 */
	void RefreshAvatarDeathPresentation();
	void RefreshVitalAttributeInitialization();
	void EvaluateDeathAfterAttributeChange(const FGameplayTag& Attribute);
	void StartAttributeTick();
	void Server_AttributeTick();
	void RefreshSeasonStandardTemperature();
	void RefreshStandardTemperature(bool bApplyReturnStep = false);
	void RefreshMovementFromBuffs();
	void BroadcastDamageEvent(const FRobotDamageEvent& DamageEvent);
	void QueueDeferredDamage(FGameplayTag DamageType, float Damage, AActor* InstigatorActor);
	void QueueDeferredAttributeDamage(FGameplayTag Attribute, float Damage);
	void RetryDeferredDamage();
	void ClearDeferredDamage();
	void ProcessBuffs(float StepSeconds);
	void ClearBuffsOnDeath();
	int32 GetBuffResistanceLevel(FGameplayTag Type) const;
	int32 GetEffectiveBuffLevel(const FActiveRobotBuff& Buff) const;
	const FRobotBuffLevelConfig* GetBuffLevelConfig(const FActiveRobotBuff& Buff) const;
	FGameplayTag ResolveDeathReason();
	void EnterNearDeath();
	void FinalizeDeath(const TFunction<void(bool, bool)>& Completion = TFunction<void(bool, bool)>());
	void HandleNearDeathExpired();
	void SchedulePaidManualReviveRetry();
	bool Server_RelifeWithAttributesInternal(const TMap<FGameplayTag, float>& ReviveAttributes, ERobotDeathState ExpectedState, bool bPersistRuntime);
	const FRobotTemperatureLevelConfig* FindTemperatureLevelConfig(float Temperature) const;
	const FRobotBuffConfig* FindBuffConfig(FGameplayTag BuffId) const;
	float FindEnergyRecoveryPerItem(const FString& ItemId) const;

	UPROPERTY(Transient)
	TMap<FGameplayTag, float> CooldownEndTimeMap;
	UPROPERTY(Transient)
	TMap<FGameplayTag, FSkillGameplayAbilityData> SkillMap;
	TMap<FString, TSubclassOf<URobotGameplayAbility>> MechanicalCoreAbilityByKey;
	TMap<TSubclassOf<URobotGameplayAbility>, FMechanicalCoreAbilityGrant> MechanicalCoreAbilityGrants;
	UPROPERTY(Transient)
	FString SelectedMechanicalCoreKey;
	TSet<FName> DamageImmunitySources;
	void RebuildSkillEntry(const FGameplayTag& SkillTag);
	static void BuildReplicatedAttributeSnapshot(UAttributeContainer* Container, TArray<FReplicatedRobotAttribute>& OutAttributes, bool bUseCurrentValues);

	UFUNCTION()
	void OnRep_CurrentAttributes();
	UFUNCTION()
	void OnRep_TotalAttributes();
	UFUNCTION()
	void OnRep_Temperature();
	UFUNCTION()
	void OnRep_ActiveBuffs();
	UFUNCTION()
	void OnRep_LastDamageEvent();
	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_DamageSynchronized(const FRobotDamageEvent& DamageEvent);

public:
	UPROPERTY(ReplicatedUsing = OnRep_DeathState)
	ERobotDeathState DeathState = ERobotDeathState::Alive;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Robot|Death", meta=(Categories="Robot.DeathReason"))
	FGameplayTag DeathReason;
	UFUNCTION()
	virtual void OnRep_DeathState(ERobotDeathState OldDeathState);
	/** 获取当前濒死剩余秒数；客户端使用复制的服务器结束时间预测显示。 */
	UFUNCTION(BlueprintPure, Category="Robot|Death")
	float GetNearDeathRemainingSeconds() const;
	bool Server_RestoreNearDeathCountdown(float RemainingSeconds);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Death")
	bool Server_RequestManualRevive();
	bool Server_RestorePendingManualRevive(const FString& PersistedTransactionId = FString());
	bool IsManualRevivePending() const { return bManualRevivePending || bManualReviveCostAlreadyPaid; }
	const FString& GetManualReviveTransactionId() const { return ManualReviveTransactionId; }
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Death")
	bool Server_RequestDeathLocationRevive();
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Death")
	bool Server_RequestTeammateRevive(APlayerState* Reviver);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Death")
	bool Server_RelifeWithAttributes(const TMap<FGameplayTag, float>& ReviveAttributes);
	/** 只有 Alive/Immortal 状态可以发起技能、物品、交互和装备等普通游戏操作。 */
	UFUNCTION(BlueprintPure, Category="Robot|Death")
	bool CanPerformGameplayActions() const;
	static bool IsGameplayActionStateAllowed(ERobotDeathState State);
	static bool IsTeammateReviveState(ERobotDeathState State, FGameplayTag Reason);
	void ClearGameplayTags();
	void GiveSkillAbility(TSubclassOf<URobotGameplayAbility> PhaseAbility);
	virtual void Req_UseSkill_Implementation(FGameplayTag SkillTag) override;
	void Server_AddSkill(FGameplayTag SkillTag, URobotGameplayAbility* Ability);
	void Server_RemoveSkill(FGameplayTag SkillTag);
	bool Server_GrantMechanicalCoreAbility(const FString& CoreKey, TSubclassOf<URobotGameplayAbility> AbilityClass);
	void Server_RemoveMechanicalCoreAbility(const FString& CoreKey);
	void Server_ClearMechanicalCoreAbilities();
	/** 选择状态只存在当前运行会话，初始化或核心运行态重建时选中第一个可用核心。 */
	UFUNCTION(Server, Reliable)
	void Server_SelectMechanicalCore(const FString& CoreKey);
	UFUNCTION(Server, Reliable)
	void Server_UseSelectedMechanicalCoreSkill();
	void ResetSelectedMechanicalCore();
	/** 服务器查询当前选中核心；宠物召唤等内置核心能力据此取得来源槽位。 */
	bool GetSelectedMechanicalCoreState(FReplicatedMechanicalCoreState& OutState) const;
	/** 普通技能返回 true；核心技能仅在所属核心已选中且未损坏时返回 true。 */
	bool CanActivateMechanicalCoreAbility(TSubclassOf<URobotGameplayAbility> AbilityClass) const;
	bool Server_AddDamageImmunitySource(FName Source);
	bool Server_RemoveDamageImmunitySource(FName Source);
	/** 是否拥有至少一个服务器权威伤害免疫来源。 */
	UFUNCTION(BlueprintPure, Category="Robot|Damage")
	bool IsDamageImmune() const;
	UFUNCTION(Client, Reliable)
	void Client_AddSkill(FGameplayTag SkillTag, FSkillGameplayAbilityData SkillData);
	UFUNCTION(Client, Reliable)
	void Client_RemoveSkill(FGameplayTag SkillTag);
	UFUNCTION(Client, Reliable)
	void Client_SetCooldownEndTime(FGameplayTag CooldownTag, float EndTime);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Attributes")
	bool Server_InitializeAttributes(const TMap<FGameplayTag, float>& InAttributes);
	/** 获取玩家基础属性层当前值，不包含核心和天赋。 */
	float GetPlayerBaseAttributeValue(const FGameplayTag& Attribute) const;
	/** 获取配置中的玩家基础属性上限；配置未包含时返回当前基础层数值。 */
	float GetPlayerBaseAttributeLimit(const FGameplayTag& Attribute) const;
	void Server_GetAttributeRuntimeState(float& OutTemperature, TArray<FActiveRobotBuff>& OutBuffs, FGameplayTag& OutDeathReason) const;
	bool Server_ApplyAttributeRuntimeState(float Temperature, const TArray<FActiveRobotBuff>& Buffs, FGameplayTag SavedDeathReason);
	bool Server_AddMechanicalCoreAttributeContainer(UMechanicalCoreAttributeContainer* CoreContainer);
	void Server_ClearMechanicalCoreAttributes();
	/** 重新计算并复制根节点递归总属性，不改写任何来源层。 */
	void Server_RefreshTotalAttributeState();
	/** 整表替换天赋层当前属性，不改写玩家基础层。 */
	bool Server_SetTalentAttributes(const TMap<FGameplayTag, float>& Attributes);
	void Server_SetMechanicalCoreCombatState(const FString& CoreKey, const FReplicatedMechanicalCoreState& State, const TMap<FGameplayTag, int32>& Resistances);
	void Server_ClearMechanicalCoreCombatStates();
	void Server_SetMechanicalCoreProjectileConfig(const FString& CoreKey, const FMechanicalCoreProjectileConfig& Config);
	bool GetSelectedMechanicalCoreProjectileConfig(FMechanicalCoreProjectileConfig& OutConfig, FString& OutCoreKey) const;
	void GetMechanicalCoreDamageTypes(TSubclassOf<URobotGameplayAbility> AbilityClass, FGameplayTagContainer& OutTypes) const;
	float GetMechanicalCoreAttackTemperatureDelta(TSubclassOf<URobotGameplayAbility> AbilityClass) const;
	float GetMechanicalCoreSkillEnergyCost(TSubclassOf<URobotGameplayAbility> AbilityClass) const;
	/** 三项生命属性是否已准备好参与自动死亡判断。 */
	UFUNCTION(BlueprintPure, Category="Robot|Attributes")
	bool AreVitalAttributesInitialized() const { return bVitalAttributesInitialized; }

	virtual float GetXAttr_Implementation(const FGameplayTag& AttrKey) override;
	/** 返回 FinalAttrHandlers 从根容器总属性计算出的最终伤害。 */
	UFUNCTION(BlueprintPure, Category="Robot|Damage")
	float GetFinalDamage();
	virtual float GetCurrentXAttr_Implementation(const FGameplayTag& AttrKey) override;
	virtual void Server_AddCurrentXAttr_Implementation(const FGameplayTag& AttrKey, float Value) override;
	/** 只修改玩家基础层当前属性；核心和天赋层必须由各自模块修改。 */
	void Server_SetPlayerBaseAttribute(const FGameplayTag& AttrKey, float Value);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Damage")
	float Server_ApplyDamage(FGameplayTag DamageType, float Damage, AActor* InstigatorActor = nullptr);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Damage")
	void Server_ApplyDamageTypes(const FGameplayTagContainer& DamageTypes, float BasePower, AActor* InstigatorActor = nullptr);
	static bool IsVitalStateDepleted(float Energy, float Core, float Structure);
	static bool ShouldEnterNearDeathForReason(FGameplayTag InDeathReason);
	static bool ResolveDamageAttributeOrder(FGameplayTag DamageType, FGameplayTag& PrimaryAttribute, FGameplayTag& SecondaryAttribute);
	float Server_ApplySingleAttributeDamage(FGameplayTag Attribute, float Damage, bool& bOutTemporarilyBlocked);
	static int32 CalculateEffectiveBuffLevel(int32 BuffLevel, int32 ResistanceLevel);
	static float CalculateTemperatureStep(float Current, float Standard, float CoolingStep, float HeatingStep);
	virtual bool CheckDie_Implementation() override;
	virtual void StartDie_Implementation() override;
	virtual void StartHitEffect_Implementation() override;

	/** 获取角色当前独立温度值。 */
	UFUNCTION(BlueprintPure, Category="Robot|Temperature")
	float GetCurrentTemperature() const { return CurrentTemperature; }

	/** 获取当前季节/环境盒计算出的标准温度。 */
	UFUNCTION(BlueprintPure, Category="Robot|Temperature")
	float GetStandardTemperature() const { return StandardTemperature; }

	/** 获取当前温度对应的输出功率和技能能耗乘数。 */
	UFUNCTION(BlueprintPure, Category="Robot|Temperature")
	float GetTemperatureOutputCoefficient() const;
	/** 前端预览任意温度的输出功率和技能能耗乘数。 */
	UFUNCTION(BlueprintPure, Category="Robot|Temperature")
	float GetOutputCoefficientForTemperature(float Temperature) const;
	/** 获取当前温度等级对每秒能耗的加减量。 */
	UFUNCTION(BlueprintPure, Category="Robot|Temperature")
	float GetTemperatureEnergyDeltaPerSecond() const;
	/** 前端预览任意温度对应的每秒能耗加减量。 */
	UFUNCTION(BlueprintPure, Category="Robot|Temperature")
	float GetEnergyDeltaForTemperature(float Temperature) const;
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Temperature")
	void Server_AddTemperature(float Delta);
	void Server_EnterTemperatureSource(const FRobotTemperatureSourceState& Source);
	void Server_LeaveTemperatureSource(FName SourceId);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Buff")
	bool Server_SetBuffSource(FName SourceId, FGameplayTag BuffId, int32 Level, bool bDecaying = false);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Buff")
	bool Server_BeginBuffDecay(FName SourceId, FGameplayTag BuffId, float LevelDownSeconds);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Buff")
	bool Server_RemoveBuffSource(FName SourceId, FGameplayTag BuffId);
	/** 指定来源的 Buff 是否仍存在于 ActiveBuffs。 */
	UFUNCTION(BlueprintPure, Category="Robot|Buff")
	bool HasBuffSource(FName SourceId, FGameplayTag BuffId) const;
	/** 获取客户端只读的当前 Buff 列表。 */
	UFUNCTION(BlueprintPure, Category="Robot|Buff")
	const TArray<FActiveRobotBuff>& GetActiveBuffs() const { return ActiveBuffs; }

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Robot|Energy")
	bool Server_UseEnergyRecoveryItem(const FString& ItemId, int64 Count);

	virtual void Server_SetCooldownEndTime_Implementation(FGameplayTag CooldownTag, double EndTime) override;
	virtual float GetCooldownRemaining_Implementation(FGameplayTag CooldownTag) const override;
	virtual bool IsOnCooldown_Implementation(FGameplayTag CooldownTag) const override;
	virtual float GetSkillCD_Implementation(FGameplayTag CooldownTag) const override;
	virtual float GetTotalEnergyCapacity_Implementation() override;
	virtual void Server_SetTotalEnergyCapacity_Implementation(float EnergyCapacity) override;
};
