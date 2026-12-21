
#pragma once

#include "CoreMinimal.h"
#include "ModularPlayerState.h"
#include "DataAsset/PlayerComponentDataAsset.h"
#include "Robot/Core/Character/RobotCharacter.h"
#include "Robot/Modules/Task/Data/TaskConfigDataAsset.h"
#include "RobotPlayerState.generated.h"
class UBaseModuleInit;
class UBaseGameLayer;
class URobotAbilitySystemComponent;
class URobotTalentTreeComponent;
class UBuildingComponent;
class UCurrencyComponent;
class UBankActorComponent;
class UMiniGameComponent;
/**
 * 只有服务器和自己需要同步给所有客户端的数据放 PlayerState里
 */
UCLASS(Config = Game)
class ROBOT_API ARobotPlayerState : public AModularPlayerState
{
	GENERATED_BODY()

public:
	ARobotPlayerState(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void PostInitializeComponents() override;
	virtual void ClientInitialize(AController* C) override;
	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	ARobotCharacter* GetRobotCharacter() const;
	ARobotPlayerController* GetRobotPlayerController() const;
	URobotAbilitySystemComponent* GetRobotAbilitySystemComponent() const { return AbilitySystemComponent; }
	/** 当前玩家是否处于可执行普通游戏操作的存活状态。 */
	UFUNCTION(BlueprintPure, Category="Robot|Death")
	bool CanPerformGameplayActions() const;
	URobotTalentTreeComponent* GetTalentTreeComponent() const { return TalentTreeComponent; }
	/** 获取拥有网络所有权的建筑请求组件。 */
	UFUNCTION(BlueprintPure, Category="Building")
	UBuildingComponent* GetBuildingComponent() const { return BuildingComponent; }
	/** 获取玩家绑定的数值货币组件。 */
	UFUNCTION(BlueprintPure, Category="Currency")
	UCurrencyComponent* GetCurrencyComponent() const { return CurrencyComponent; }
	/** 获取玩家银行兑换组件。 */
	UFUNCTION(BlueprintPure, Category="Bank")
	UBankActorComponent* GetBankComponent() const { return BankComponent; }
	/** 获取玩家侧小游戏组件。 */
	UFUNCTION(BlueprintPure, Category="MiniGame")
	UMiniGameComponent* GetMiniGameComponent() const { return MiniGameComponent; }
	UFUNCTION(BlueprintPure, Category="MiniGame")
	bool IsMiniGameLocked() const { return bMiniGameLocked; }
	/** 服务器分配并从角色档案恢复的稳定游戏玩家身份。 */
	UFUNCTION(BlueprintPure, Category="Robot|Identity")
	const FString& GetPlayerAccountId() const { return PlayerAccountId; }
	/** 仅服务器在完成角色档案校验后设置。 */
	void Server_SetPlayerAccountId(const FString& InPlayerAccountId);
	bool Server_TryLockMiniGame();
	void Server_UnlockMiniGame();

private:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Robot|PlayerState", Meta = (AllowPrivateAccess = "true"))
	TObjectPtr<URobotAbilitySystemComponent> AbilitySystemComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Robot|PlayerState", Meta = (AllowPrivateAccess = "true"))
	TObjectPtr<URobotTalentTreeComponent> TalentTreeComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Robot|PlayerState", Meta=(AllowPrivateAccess="true"))
	TObjectPtr<UBuildingComponent> BuildingComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Robot|PlayerState", Meta=(AllowPrivateAccess="true"))
	TObjectPtr<UCurrencyComponent> CurrencyComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Robot|PlayerState", Meta=(AllowPrivateAccess="true"))
	TObjectPtr<UBankActorComponent> BankComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Robot|PlayerState", Meta=(AllowPrivateAccess="true"))
	TObjectPtr<UMiniGameComponent> MiniGameComponent;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="Robot|PlayerState", Meta=(AllowPrivateAccess="true"))
	bool bMiniGameLocked = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="Robot|Identity", Meta=(AllowPrivateAccess="true"))
	FString PlayerAccountId;

	UPlayerComponentDataAsset* GetPlayerComponentDataAsset();
	UTaskConfigDataAsset* GetTaskConfigDataAsset();
	UFUNCTION()
	void Init();
	UFUNCTION()
	void OnModuleInit();
	void InitGameLayer();
	void InitDataAsset();
	UFUNCTION()
	void OnDataAssetLoaded();
	void InitTaskComponent();
	bool bDeathDropRequested = false;
	bool bDeathPreparationPending = false;
	bool bDeathTalentResetPrepared = false;
	bool bDeathDropCommitted = false;
	bool bDeathDropRequiresRecovery = false;
	TArray<TFunction<void(bool, bool)>> PendingDeathDropCallbacks;
	FTimerHandle DeathDropRetryTimer;
	bool bHasPendingDeathTransform = false;
	FTransform PendingDeathTransform = FTransform::Identity;
	void CompletePendingDeathDropCallbacks(bool bSucceeded, bool bCanRestoreSource);
	void ScheduleDeathDropRetry();

public:
	/** 请求退出当前游戏并触发服务器存档流程。 */
	UFUNCTION(Server, Reliable, BlueprintCallable)
	void Req_QuitGame();

	void HandleServerDeath(bool bPersistRuntime = true,
		const TFunction<void(bool, bool)>& Completion = TFunction<void(bool, bool)>());
	void HandleServerRelife(bool bPersistRuntime = true);
	void HandleServerManualReviveDrop(
		const TFunction<void(bool, bool)>& Callback);
	/** 濒死玩家手动重生请求；正式死亡不能新发起，费用、属性和出生点由 ASC 配置决定。 */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Robot|Death")
	void Req_ManualRevive();
	/** 存活施救者请求在目标濒死位置使用能量恢复道具救援目标。 */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Robot|Death")
	void Req_ReviveTeammate(ARobotPlayerState* TargetPlayerState);
	/** 存活时使用自身背包中的能量恢复道具。 */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="Robot|Energy")
	void Req_UseEnergyRecoveryItem(const FString& ItemId, int64 Count = 1);
	/** 兼容旧接口；核心安装必须改用核心维修台上的 Controller 请求。 */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="MechanicalCore")
	void Req_EquipMechanicalCore(const FString& CoreItemId, int32 PreferredSlot = -1);
	/** 兼容旧接口；核心卸载必须改用核心维修台上的 Controller 请求。 */
	UFUNCTION(Server, Reliable, BlueprintCallable, Category="MechanicalCore")
	void Req_UnequipMechanicalCore(int32 SlotIndex);
};
