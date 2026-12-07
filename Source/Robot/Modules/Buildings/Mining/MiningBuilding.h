#pragma once

#include "CoreMinimal.h"
#include "MiningTypes.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "MiningBuilding.generated.h"

class USceneComponent;

/** 矿物挖掘台配置、复制状态和交互距离组件。 */
UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API UMiningBuildingComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	/** 创建矿机交互组件并启用服务器状态复制。 */
	UMiningBuildingComponent();
	/** 组件开始运行时向矿机子系统注册。 */
	virtual void BeginPlay() override;
	/** 组件卸载时解除运行时引用。 */
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	/** 注册矿种、产量、时间和耐久复制字段。 */
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	/** 校验矿种、产物、生产周期、领取上限和耐久配置。 */
	bool ValidateConfiguration(FString& OutError) const;

	/** 工作台最大交互距离。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Mining|Security",
		meta=(ClampMin="50.0", ClampMax="1000.0"))
	float MaxAccessDistance = 300.0f;
	/** 新矿机默认选中的矿物类型。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Mining|Config")
	FName DefaultMineralType;
	/** 矿物类型到生产规则的配置。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Mining|Config")
	TMap<FName, FMineralExtractionRule> MineralRules;
	/** 矿机最大耐久；建筑道具配方的 Value 应配置为新矿机初始耐久。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Mining|Config", meta=(ClampMin="1"))
	int32 MaxDurability = 100;

	/** 当前矿物类型。 */
	UFUNCTION(BlueprintPure, Category="Mining")
	FName GetMineralType() const { return MineralType; }
	/** 最近一次服务器结算时的待领取数量。 */
	UFUNCTION(BlueprintPure, Category="Mining")
	int64 GetReplicatedPendingOutput() const { return PendingOutputCount; }
	/** 按复制时间戳在客户端估算当前待领取数量。 */
	UFUNCTION(BlueprintPure, Category="Mining")
	int64 GetEstimatedPendingOutput() const;
	/** 当前剩余耐久。 */
	UFUNCTION(BlueprintPure, Category="Mining")
	int32 GetDurability() const { return Durability; }
	/** 查找并校验矿物配置。 */
	const FMineralExtractionRule* FindRule(FName InMineralType) const;
	/** 客户端距离预检。 */
	UFUNCTION(BlueprintPure, Category="Mining")
	bool Client_IsWithinAccessRange(const APawn* Pawn) const;
	/** 服务器距离和建筑状态权威校验。 */
	bool Server_IsWithinAccessRange(const APawn* Pawn) const;
	/** 子系统把世界存档状态同步至组件和客户端。 */
	void Server_ApplyState(const FMiningBuildingState& State);

private:
	/** 服务器选中的矿物类型。 */
	UPROPERTY(Replicated)
	FName MineralType;
	/** 最近一次生产周期结算时间。 */
	UPROPERTY(Replicated)
	int64 LastUpdateUnixSeconds = 0;
	/** 最近一次同步时已经经过的服务器世界运行秒数。 */
	UPROPERTY(Replicated)
	double ProductionElapsedAtSync = 0.0;
	/** 最近一次同步对应的 GameState 服务器世界时间。 */
	UPROPERTY(Replicated)
	double ProductionSyncServerWorldTime = 0.0;
	/** 最近一次同步时已生产但未领取的数量。 */
	UPROPERTY(Replicated)
	int64 PendingOutputCount = 0;
	/** 当前剩余耐久。 */
	UPROPERTY(Replicated)
	int32 Durability = 0;
};

/** 定时产出、领取时消耗耐久的公共矿物挖掘工作台。 */
UCLASS(Blueprintable)
class ROBOT_API AMiningBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建矿机建筑根组件和生产组件。 */
	AMiningBuilding();
	/** 初始化建筑数据后注册矿机世界状态。 */
	virtual void SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId, const FString& InParentUniqueId, EBuildingState InState, int64 InBuildStartTime, int64 InBuildTime, float InMaxHealth, float InCurrentHealth) override;
	/** 有待领取产物或领取事务时拒绝普通拆卸。 */
	virtual bool CanDismantleBuilding() const override;
	/** 建筑拆除或摧毁后请求删除矿机世界状态。 */
	virtual void HandleServerDismantled() override;

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Mining")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 矿物生产组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Mining")
	TObjectPtr<UMiningBuildingComponent> MiningComponent;
};
