
#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "Robot/Core/Character/RobotDeathState.h"
#include "RobotHealthComponent.generated.h"

class URobotAbilitySystemComponent;
class URobotHealthComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FRobotHealth_DeathEvent, AActor*, OwningActor);
/** 保留给现有角色蓝图事件节点使用的结构属性变化签名；权威属性写入不由健康组件负责。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FRobotStructure_AttributeChanged, URobotHealthComponent*, HealthComponent, float, OldValue, float, NewValue, AActor*, Instigator);

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API URobotHealthComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	URobotHealthComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	/** 清除当前 ASC 上由死亡表现维护的标签。 */
	void ClearGameplayTags();
	/** 当前 Avatar 最近一次接收的死亡状态。 */
	ERobotDeathState ObservedDeathState = ERobotDeathState::Alive;

public:
	/** 接收 ASC 权威或复制的死亡状态，只更新当前 Avatar 表现与事件。 */
	void HandleDeathStateChanged(ERobotDeathState NewDeathState);
	/** 当所有者开始死亡流程时通知客户端。 */
	UPROPERTY(BlueprintAssignable)
	FRobotHealth_DeathEvent OnDeathStarted;

	/** 当所有者完成死亡流程时通知客户端。 */
	UPROPERTY(BlueprintAssignable)
	FRobotHealth_DeathEvent OnDeathFinished;
	/** 在服务器提交足以耗尽核心与基础结构属性的结构伤害。 */
	virtual void DamageSelfDestruct(bool bFellOutOfWorld = false);

	/** 绑定 PlayerState 上的 ASC，并立即同步当前死亡表现。 */
	UFUNCTION(Category = "Robot|Health")
	void InitializeWithAbilitySystem(URobotAbilitySystemComponent* InASC);
	/** 解除 ASC 绑定并清理由本组件维护的死亡标签。 */
	UFUNCTION(Category = "Robot|Health")
	void UninitializeFromAbilitySystem();

protected:
	/** PlayerState 上的权威 ASC；健康组件不拥有属性或死亡数据。 */
	UPROPERTY()
	TObjectPtr<URobotAbilitySystemComponent> AbilitySystemComponent;

public:
	/** 查询或计算 GetDeathState。 */
	UFUNCTION(BlueprintCallable, Category = "Robot|Health")
	ERobotDeathState GetDeathState() const;

	/** 查询或计算 IsDeadOrDying。 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Robot|Health", Meta = (ExpandBoolAsExecs = "ReturnValue"))
	bool IsDeadOrDying() const
	{
		const ERobotDeathState CurrentState = GetDeathState();
		return CurrentState == ERobotDeathState::DBNO || CurrentState == ERobotDeathState::Death;
	}
};
