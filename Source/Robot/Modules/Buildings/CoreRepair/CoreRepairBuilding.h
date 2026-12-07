#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"
#include "CoreRepairBuilding.generated.h"

class USceneComponent;

/** 放入受损核心和对应材料、计时完成后产出已维修核心的组件。 */
UCLASS(ClassGroup=(Repair), meta=(BlueprintSpawnableComponent))
class ROBOT_API UCoreRepairComponent : public UCraftingComponent
{
	GENERATED_BODY()

public:
	/** 创建核心维修合成组件并设置维修配方分组。 */
	UCoreRepairComponent();

	/** 固定基础维修秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Repair|Core", meta=(ClampMin="0"))
	int64 BaseRepairSeconds = 10;
	/** 每恢复一点核心属性增加的秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Repair|Core", meta=(ClampMin="0.0"))
	float SecondsPerRestoredPoint = 0.1f;
	/** 单次核心维修最大耗时。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Repair|Core", meta=(ClampMin="0"))
	int64 MaxRepairSeconds = 3600;
	/** 是否必须具备把全部受损属性修满的材料。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Repair|Core")
	bool bRequireFullRepair = false;

	/** 校验核心维修时间配置。 */
	virtual bool ValidateConfiguration(FString& OutError) const override;
	/** 服务器使用指定工作台槽位中的核心和匹配材料启动计时维修。 */
	bool Server_StartCoreRepair(ARobotPlayerState* PlayerState, int32 CoreSlot);
	/** 服务器通过本维修台附近的交互入口安装玩家背包中的机械核心；核心事务仍由机械核心子系统提交。 */
	bool Server_EquipCore(ARobotPlayerState* PlayerState, const FString& CoreItemId,
		int32 PreferredSlot = INDEX_NONE);
	/** 服务器通过本维修台附近的交互入口卸载指定机械核心。 */
	bool Server_UnequipCore(ARobotPlayerState* PlayerState, int32 CoreSlot);
	/** 客户端根据复制的容器状态检查指定槽位是否可发起核心维修。 */
	UFUNCTION(BlueprintPure, Category="Repair|Core")
	bool Client_CanStartCoreRepair(int32 CoreSlot) const;
	/** 客户端检查核心安装/卸载的维修台交互条件。 */
	UFUNCTION(BlueprintPure, Category="Repair|Core")
	bool Client_CanOperateCore() const;
};

/** 核心道具维修工作台。 */
UCLASS(Blueprintable)
class ROBOT_API ACoreRepairBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建核心维修建筑根组件和维修组件。 */
	ACoreRepairBuilding();

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Repair|Core")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 核心维修组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Repair|Core")
	TObjectPtr<UCoreRepairComponent> RepairComponent;
};
