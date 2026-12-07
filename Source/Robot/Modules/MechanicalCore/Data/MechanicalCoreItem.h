
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/MechanicalCore/Cfgs/MechanicalCoreConfig.h"
#include "MechanicalCoreData.h"
#include "Robot/Modules/MechanicalCore/Attribute/MechanicalCoreAttributeContainer.h"
#include "MechanicalCoreItem.generated.h"

/** 将机械核心实例数据与只读配置绑定的运行时对象。 */
UCLASS()
class ROBOT_API UMechanicalCoreItem : public UMechanicalCoreAttributeContainer
{
	GENERATED_BODY()

public:
	bool Initialize(const FMechanicalCoreData& InData, const FMechanicalCoreConfig& InConfig,
		const FString& CoreKey)
	{
		TMap<FGameplayTag, float> RuntimeAttributes;
		for (const TPair<FGameplayTag, float>& Pair : InConfig.Attributes)
		{
			const float Maximum = FMath::Max(0.0f, Pair.Value);
			RuntimeAttributes.Add(Pair.Key,
				FMath::Clamp(InData.XAttribute.FindRef(Pair.Key), 0.0f, Maximum));
		}
		return InitializeCoreAttribute(InData.MechanicalCoreCfgId, CoreKey, RuntimeAttributes);
	}
};
