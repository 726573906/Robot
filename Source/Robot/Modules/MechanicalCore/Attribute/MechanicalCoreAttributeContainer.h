
#pragma once

#include "Robot/Core/Character/Attribute/AttributeContainer.h"
#include "MechanicalCoreAttributeContainer.generated.h"

/** 已装备机械核心属性列表节点；稳定 Key 为 202。 */
UCLASS(BlueprintType)
class ROBOT_API UMechanicalCoreListAttributeContainer : public UAttributeContainer
{
	GENERATED_BODY()

public:
	UMechanicalCoreListAttributeContainer();
};

/** 单个核心道具实例的属性节点，Key 由装备槽位或业务实例标识提供。 */
UCLASS(BlueprintType)
class ROBOT_API UMechanicalCoreAttributeContainer : public UAttributeContainer
{
	GENERATED_BODY()

	UPROPERTY()
	FString CoreItemId;

public:
	bool InitializeCoreAttribute(const FString& InCoreItemId, const FString& InKey,
		const TMap<FGameplayTag, float>& InAttributes);
	const FString& GetCoreItemId() const { return CoreItemId; }
};
