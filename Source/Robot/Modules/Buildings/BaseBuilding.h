
#pragma once

#include "CoreMinimal.h"
#include "Cfgs/BuildingConfig.h"
#include "Data/BuildingRepairData.h"
#include "Data/ControlConsoleData.h"
#include "Data/BuildingState.h"
#include "BuildingInteractionInterface.h"
#include "GameFramework/Actor.h"
#include "BaseBuilding.generated.h"


UCLASS()
class ROBOT_API ABaseBuilding : public AActor, public IBuildingInteractionInterface
{
	GENERATED_BODY()

public:
	ABaseBuilding();

protected:
	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UPROPERTY(Transient)
	FBuildingConfig BuildingConfig;
	UPROPERTY(Replicated)
	FString UniqueId;
	UPROPERTY(Replicated)
	FString ParentUniqueId;
	UPROPERTY(Replicated)
	FString BuildingItemId;
	UPROPERTY(Replicated)
	int64 BuildStartTime = 0;
	UPROPERTY(Replicated)
	int64 BuildTime = 0;
	UPROPERTY(Replicated)
	double BuildElapsedAtSync = 0.0;
	UPROPERTY(Replicated)
	double BuildSyncServerWorldTime = 0.0;
	UPROPERTY(ReplicatedUsing=OnRep_BuildingState)
	EBuildingState BuildingState = EBuildingState::Building;
	UPROPERTY(ReplicatedUsing=OnRep_CurrentHealth)
	float MaxHealth = 1.0f;
	UPROPERTY(ReplicatedUsing=OnRep_CurrentHealth)
	float CurrentHealth = 1.0f;
	/** 建筑通用维修入口允许的最大交互距离。 */
	UPROPERTY(EditDefaultsOnly, Category="Building|Repair", meta=(ClampMin="50.0", ClampMax="1000.0"))
	float RepairAccessDistance = 300.0f;
	UPROPERTY(ReplicatedUsing=OnRep_BuildingRepairData)
	FBuildingRepairData BuildingRepairData;
	UPROPERTY(ReplicatedUsing=OnRep_ControlConsoleData)
	FControlConsoleBuildingData ControlConsoleData;
	UPROPERTY(Transient)
	EBuildingHealthState BuildingHealthState = EBuildingHealthState::Normal;
	bool bBuildingHealthStateInitialized = false;

	UFUNCTION()
	void OnRep_BuildingState();
	UFUNCTION()
	void OnRep_CurrentHealth();
	UFUNCTION()
	void OnRep_BuildingRepairData();
	UFUNCTION()
	void OnRep_ControlConsoleData();
	EBuildingHealthState CalculateBuildingHealthState() const;
	void RefreshBuildingHealthState(bool bForceUpdate = false);

public:
	virtual void Tick(float DeltaTime) override;
	virtual float TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent,
		AController* EventInstigator, AActor* DamageCauser) override;
	UFUNCTION(BlueprintNativeEvent, Category="Building|Damage")
	float ModifyIncomingDamage(float RawDamage, AActor* DamageCauser) const;
	/** 蓝图可重写的建筑耐久表现刷新接口。 */
	UFUNCTION(BlueprintNativeEvent, Category="Building|Presentation")
	void BP_OnBuildingHealthStateChanged(EBuildingHealthState NewState);
	virtual FString Building_GetUniqueId_Implementation() const override { return UniqueId; }
	virtual FString Building_GetParentUniqueId_Implementation() const override { return ParentUniqueId; }
	virtual EBuildingState Building_GetState_Implementation() const override { return BuildingState; }
	virtual float Building_GetMaxHealth_Implementation() const override { return MaxHealth; }
	virtual float Building_GetCurrentHealth_Implementation() const override { return CurrentHealth; }
	virtual EBuildingHealthState Building_GetHealthState_Implementation() const override { return BuildingHealthState; }
	virtual bool Building_CanRepair_Implementation() const override { return CanRepairBuilding(); }
	virtual bool Building_IsRepairing_Implementation() const override { return IsBuildingRepairing(); }
	virtual bool Building_CanInteract_Implementation() const override { return CanInteractWithBuilding(); }
	virtual FBuildingRepairData Building_GetRepairData_Implementation() const override { return BuildingRepairData; }
	virtual FControlConsoleBuildingData Building_GetControlConsoleData_Implementation() const override { return ControlConsoleData; }

	virtual void SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId = FString(),
		const FString& InParentUniqueId = FString(), EBuildingState InState = EBuildingState::Building,
		int64 InBuildStartTime = 0, int64 InBuildTime = 0, float InMaxHealth = 1.0f,
		float InCurrentHealth = 1.0f);
	void SetBuildingState(EBuildingState InState);
	void SetHealth(float InCurrentHealth, float InMaxHealth);
	void SetBuildingRepairData(const FBuildingRepairData& InRepairData);
	/** 建筑统一放置接口；独立建筑默认允许，专用建筑可按世界和父建筑增加规则。 */
	virtual bool CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
		const ABaseBuilding* ParentBuilding, FString& OutReason) const;
	/** 返回新建实例的专用运行数据；None 保持原有独立建筑路径。 */
	virtual FControlConsoleBuildingData GetInitialControlConsoleData() const;
	void SetControlConsoleData(const FControlConsoleBuildingData& InData);
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	FControlConsoleBuildingData GetControlConsoleBuildingData() const { return ControlConsoleData; }

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBuildingStateChanged, EBuildingState, NewState);
	/** OnBuildingStateChanged 事件委托。 */
	UPROPERTY(BlueprintAssignable, Category="Building")
	FOnBuildingStateChanged OnBuildingStateChanged;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnBuildingHealthChanged, float, NewHealth, float, NewMaxHealth);
	/** OnBuildingHealthChanged 事件委托。 */
	UPROPERTY(BlueprintAssignable, Category="Building")
	FOnBuildingHealthChanged OnBuildingHealthChanged;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBuildingRepairStateChanged, const FBuildingRepairData&, RepairData);
	/** 建筑维修任务状态变化事件。 */
	UPROPERTY(BlueprintAssignable, Category="Building|Repair")
	FOnBuildingRepairStateChanged OnBuildingRepairStateChanged;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBuildingHealthStateChanged, EBuildingHealthState, NewState);
	/** 建筑耐久表现状态变化事件。 */
	UPROPERTY(BlueprintAssignable, Category="Building|Presentation")
	FOnBuildingHealthStateChanged OnBuildingHealthStateChanged;

	/** 查询或计算 GetUniqueId。 */
	UFUNCTION(BlueprintPure, Category="Building")
	FString GetUniqueId() const { return UniqueId; }
	/** 查询或计算 GetParentUniqueId。 */
	UFUNCTION(BlueprintPure, Category="Building")
	FString GetParentUniqueId() const { return ParentUniqueId; }
	/** 查询或计算 GetBuildingState。 */
	UFUNCTION(BlueprintPure, Category="Building")
	EBuildingState GetBuildingState() const { return BuildingState; }
	/** 查询或计算 GetBuildStartTime。 */
	UFUNCTION(BlueprintPure, Category="Building")
	int64 GetBuildStartTime() const { return BuildStartTime; }
	/** 查询或计算 GetBuildTime。 */
	UFUNCTION(BlueprintPure, Category="Building")
	int64 GetBuildTime() const { return BuildTime; }
	/** 查询或计算 GetBuildElapsedTime。 */
	UFUNCTION(BlueprintPure, Category="Building")
	int64 GetBuildElapsedTime() const;
	/** 查询或计算 GetBuildProgress。 */
	UFUNCTION(BlueprintPure, Category="Building")
	float GetBuildProgress() const;
	/** 查询或计算 GetMaxHealth。 */
	UFUNCTION(BlueprintPure, Category="Building")
	float GetMaxHealth() const { return MaxHealth; }
	/** 查询或计算 GetCurrentHealth。 */
	UFUNCTION(BlueprintPure, Category="Building")
	float GetCurrentHealth() const { return CurrentHealth; }
	/** 查询建筑当前耐久表现状态。 */
	UFUNCTION(BlueprintPure, Category="Building|Presentation")
	EBuildingHealthState GetBuildingHealthState() const { return BuildingHealthState; }
	/** 建筑是否配置了维修道具。 */
	UFUNCTION(BlueprintPure, Category="Building|Repair")
	bool CanRepairBuilding() const { return !BuildingConfig.RepairItemIds.IsEmpty(); }
	/** 建筑是否正在维修；维修中不能再次提交道具。 */
	UFUNCTION(BlueprintPure, Category="Building|Repair")
	bool IsBuildingRepairing() const { return BuildingRepairData.IsActive(); }
	/** 查询当前建筑维修任务。 */
	UFUNCTION(BlueprintPure, Category="Building|Repair")
	FBuildingRepairData GetBuildingRepairData() const { return BuildingRepairData; }
	/** 查询玩家是否在建筑通用维修入口范围内；血量为 0 仍允许查询。 */
	UFUNCTION(BlueprintPure, Category="Building|Repair")
	bool IsWithinRepairAccessRange(const APawn* Pawn) const;
	/** 建筑只有建造完成且仍有生命值时才允许进入箱子等交互流程。 */
	UFUNCTION(BlueprintPure, Category="Building")
	virtual bool CanInteractWithBuilding() const;
	/** 拆除前的建筑子功能统一守卫；例如矿机仍有待领取产物时拒绝拆除。 */
	virtual bool CanDismantleBuilding() const { return true; }
	/** 服务器确认拆除后通知子类清理只属于该建筑实例的状态。 */
	virtual void HandleServerDismantled() {}

	/** 执行 ItemId。 */
	UFUNCTION(BlueprintPure)
	FString ItemId() const
	{
		return BuildingItemId;
	};
};
