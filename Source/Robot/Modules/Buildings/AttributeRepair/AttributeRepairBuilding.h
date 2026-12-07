#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"
#include "AttributeRepairBuilding.generated.h"

class USceneComponent;

/** 玩家属性维修设施中单项属性的材料、恢复量和计时配置。 */
USTRUCT(BlueprintType)
struct FPlayerAttributeRepairRule
{
	GENERATED_BODY()

	/** 对应属性的维修材料道具 ID。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString MaterialItemId;
	/** 维修材料实例值。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 MaterialValue = 0;
	/** 每件材料恢复的当前属性值。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0001"))
	float RestorePerItem = 1.0f;
	/** 固定基础维修秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 BaseDurationSeconds = 5;
	/** 每件材料增加的维修秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 DurationPerItemSeconds = 1;
	/** 单次任务材料上限；0 表示不额外限制。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 MaxMaterialPerTask = 0;
	/** 单次任务最大耗时。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 MaxDurationSeconds = 3600;

	/** 判断该规则能否进入属性维修主流程。 */
	bool IsValid() const
	{
		return !MaterialItemId.IsEmpty() && FMath::IsFinite(RestorePerItem) && RestorePerItem > 0.0f
			&& BaseDurationSeconds >= 0 && DurationPerItemSeconds >= 0 && MaxMaterialPerTask >= 0
			&& MaxDurationSeconds >= 0;
	}
};

/** 使用已提交材料恢复发起玩家当前属性的计时维修组件。 */
UCLASS(ClassGroup=(Repair), meta=(BlueprintSpawnableComponent))
class ROBOT_API UPlayerAttributeRepairComponent : public UCraftingComponent
{
	GENERATED_BODY()

public:
	/** 创建玩家属性维修合成组件并设置维修配方分组。 */
	UPlayerAttributeRepairComponent();

	/** 属性 Tag 到维修规则的配置。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Repair|Player", meta=(Categories="XAttrKey"))
	TMap<FGameplayTag, FPlayerAttributeRepairRule> AttributeRepairRules;

	/** 校验全部属性维修规则，保证属性键和材料规则可以进入服务器主流程。 */
	virtual bool ValidateConfiguration(FString& OutError) const override;
	/** 服务器提交指定数量的已存入材料并启动当前玩家属性维修。 */
	bool Server_StartPlayerAttributeRepair(ARobotPlayerState* PlayerState, FGameplayTag Attribute, int64 MaterialCount);
	/** 客户端根据复制状态、配置和已提交材料预检查玩家属性维修。 */
	UFUNCTION(BlueprintPure, Category="Repair|Player")
	bool Client_CanStartPlayerAttributeRepair(const ARobotPlayerState* PlayerState, FGameplayTag Attribute, int64 MaterialCount) const;
	/** 返回指定属性的维修材料、恢复量和耗时规则。 */
	const FPlayerAttributeRepairRule* FindRepairRule(const FGameplayTag& Attribute) const;
};

/** 玩家当前属性维修工作台。 */
UCLASS(Blueprintable)
class ROBOT_API APlayerAttributeRepairBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建玩家属性维修建筑根组件和维修组件。 */
	APlayerAttributeRepairBuilding();

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Repair|Player")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 玩家属性维修组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Repair|Player")
	TObjectPtr<UPlayerAttributeRepairComponent> RepairComponent;
};
