#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "TrapBuilding.generated.h"

class USceneComponent;
class USphereComponent;

/** 一个仍在陷阱范围内的服务器目标及其下一次允许受伤时间。 */
struct FTrapTargetState
{
	TWeakObjectPtr<AActor> Target;
	double NextDamageTime = 0.0;
};

/**
 * 伤害陷阱建筑。
 *
 * 陷阱沿用 ABaseBuilding 的建造、耐久、受击、存档和维修流程；只有在服务器
 * 上且建筑已完成、耐久大于 0 时，才会检测范围内的 Actor 并按目标独立间隔
 * 造成伤害。目标可以是玩家、怪物、其他建筑或任何实现 TakeDamage 的 Actor。
 */
UCLASS(Blueprintable)
class ROBOT_API ATrapBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	ATrapBuilding();

	virtual void Tick(float DeltaTime) override;
	virtual void SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId = FString(),
		const FString& InParentUniqueId = FString(), EBuildingState InState = EBuildingState::Building,
		int64 InBuildStartTime = 0, int64 InBuildTime = 0, float InMaxHealth = 1.0f,
		float InCurrentHealth = 1.0f) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** 陷阱场景根组件，蓝图可在其上挂载网格、音效和其他表现组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Trap")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 服务器范围检测组件；半径由建筑配置 TrapTriggerRadius 设置。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Trap")
	TObjectPtr<USphereComponent> TriggerVolume;

	/** 当前生效的伤害类型。 */
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Trap|Damage", meta=(Categories="DamageType"))
	FGameplayTag DamageType;
	/** 当前生效的单次伤害值。 */
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Trap|Damage", meta=(ClampMin="0.0"))
	float DamageValue = 10.0f;
	/** 同一目标的伤害触发间隔（秒）。 */
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Trap|Damage", meta=(ClampMin="0.05"))
	float DamageIntervalSeconds = 1.0f;
	/** 伤害检测范围半径（厘米）。 */
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Trap|Damage", meta=(ClampMin="1.0"))
	float TriggerRadius = 150.0f;

	/** 查询当前陷阱是否满足产生伤害的条件。 */
	UFUNCTION(BlueprintPure, Category="Trap|Damage")
	bool IsTrapDamageActive() const;

	/** 每次服务器触发一次目标伤害后，在服务器和所有客户端调用的蓝图表现接口。 */
	UFUNCTION(BlueprintImplementableEvent, Category="Trap|Presentation")
	void BP_OnTrapDamageTriggered(AActor* TargetActor, float AppliedDamage, FGameplayTag InDamageType);

protected:
	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_TrapDamageTriggered(AActor* TargetActor, float AppliedDamage,
		FGameplayTag InDamageType);

private:
	void RefreshTriggerVolume();
	void ProcessTrapTargets();
	float ApplyTrapDamage(AActor* TargetActor);

	TArray<FTrapTargetState> TargetStates;
};
