#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "WallBuilding.generated.h"

class USceneComponent;

/**
 * 纯结构墙体建筑。
 *
 * 墙体只使用 ABaseBuilding 提供的建造、耐久、伤害、同步、存档和拆除能力，
 * 不挂载仓库、制造或其他可交互功能组件。墙体的外观和碰撞由对应的资产配置
 * （ItemConfig.Actor 指向本类或其蓝图子类）提供。
 */
UCLASS(Blueprintable)
class ROBOT_API AWallBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建墙体的场景根组件；所有基础建筑生命周期由 ABaseBuilding 处理。 */
	AWallBuilding();

	/** 墙体场景根组件，供墙体蓝图挂载网格和碰撞组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Wall")
	TObjectPtr<USceneComponent> SceneRoot;
};
