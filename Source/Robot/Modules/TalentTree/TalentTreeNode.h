
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "TalentTreeNode.generated.h"

/** 天赋节点类型标记；具体节点类型使用 GameplayTag 配置，不把业务类型硬编码到 C++。 */
UCLASS(BlueprintType, Blueprintable)
class ROBOT_API URobotTalentTreeNode : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="TalentTree")
	FGameplayTag Node;

	/** 判断输入 Tag 是否与当前节点完全一致。 */
	UFUNCTION(BlueprintPure, Category="TalentTree")
	bool IsNodeType(const FGameplayTag& InNode) const
	{
		return Node.IsValid() && InNode.IsValid() && Node == InNode;
	}
};

