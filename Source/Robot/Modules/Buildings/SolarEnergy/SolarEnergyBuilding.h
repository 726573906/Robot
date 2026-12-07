#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"
#include "SolarEnergyBuilding.generated.h"

class USceneComponent;

/** 太阳能材料转化组件；配方表使用 SolarEnergy 分组配置材料、产物和耗时。 */
UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API USolarEnergyComponent : public UCraftingComponent
{
	GENERATED_BODY()

public:
	/** 创建太阳能转化组件并设置太阳能配方分组。 */
	USolarEnergyComponent();
	/** 校验太阳能分组至少存在一个有效的材料转换配方。 */
	virtual bool ValidateConfiguration(FString& OutError) const override;
};

/** 公共太阳能能源转化工作台；材料、任务和产物随建筑保存，任何玩家均可交互。 */
UCLASS(Blueprintable)
class ROBOT_API ASolarEnergyBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建太阳能建筑根组件和转化组件。 */
	ASolarEnergyBuilding();

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="SolarEnergy")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 共享的太阳能材料转化组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="SolarEnergy")
	TObjectPtr<USolarEnergyComponent> SolarEnergyComponent;
};
