
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "UObject/Interface.h"
#include "AttributeContainerInterface.generated.h"

UINTERFACE()
class UAttributeContainerInterface : public UInterface
{
	GENERATED_BODY()
};

class ROBOT_API IAttributeContainerInterface
{
	GENERATED_BODY()

public:
	/** 获取根容器递归总属性；派生 Tag 通过 FinalAttrHandlers 计算。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	float GetXAttr(const FGameplayTag& AttrKey);
	/** 获取根容器递归累加后的当前总属性，不执行派生属性处理。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	float GetCurrentXAttr(const FGameplayTag& AttrKey);
	/** 仅由服务器增减玩家基础层指定属性，结果只限制为非负有限值。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void Server_AddCurrentXAttr(const FGameplayTag& AttrKey, float Value);
	/** 判断三项关键属性是否达到死亡边界。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	bool CheckDie();
	/** 进入实现定义的权威死亡或濒死流程。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void StartDie();
	/** 触发受击表现，不负责修改权威属性。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void StartHitEffect();
	
};
