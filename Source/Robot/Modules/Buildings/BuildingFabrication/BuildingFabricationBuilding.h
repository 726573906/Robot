#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"
#include "BuildingFabricationBuilding.generated.h"

class USceneComponent;

/** 建筑制作组件；BuildingFabrication 分组中的配方产物必须配置为可放置建筑道具。 */
UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API UBuildingFabricationComponent : public UCraftingComponent
{
	GENERATED_BODY()

public:
	/** 创建建筑制作组件并设置建筑制作配方分组。 */
	UBuildingFabricationComponent();

	/** 本工作台必须产出的建筑道具 ID；需要配置需求中的全部其他建筑，空集合视为无效配置。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="BuildingFabrication|Config")
	TSet<FString> CraftableBuildingItemIds;

	/** 校验目标建筑、建筑配置和制造配方是否形成完整覆盖。 */
	virtual bool ValidateConfiguration(FString& OutError) const override;
	/** 服务器确认配方产物属于允许的建筑道具后启动制作。 */
	virtual bool Server_StartCrafting(ARobotPlayerState* PlayerState, const FString& RecipeId) override;
};

/** 制作天赋台、维修台、复活台、合成台、图鉴台、太阳能台、矿机、回收机和墙体的公共工作台。 */
UCLASS(Blueprintable)
class ROBOT_API ABuildingFabricationBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建建筑制作工作台根组件和制造组件。 */
	ABuildingFabricationBuilding();

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="BuildingFabrication")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 共享的建筑道具制作组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="BuildingFabrication")
	TObjectPtr<UBuildingFabricationComponent> FabricationComponent;
};
