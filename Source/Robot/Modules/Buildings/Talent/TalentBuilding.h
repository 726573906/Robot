#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "Robot/Modules/TalentTree/TalentTreeTypes.h"
#include "TalentBuilding.generated.h"

class ARobotPlayerState;
class USceneComponent;

UCLASS(ClassGroup=(Talent), meta=(BlueprintSpawnableComponent))
class ROBOT_API UTalentBuildingComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	/** 创建天赋工作台交互组件。 */
	UTalentBuildingComponent();

	/** 玩家使用天赋工作台时允许的最大距离。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Talent|Security",
		meta=(ClampMin="50.0", ClampMax="1000.0"))
	float MaxAccessDistance = 300.0f;

	/** 校验交互距离和天赋树主配置。 */
	bool ValidateConfiguration(FString& OutError) const;
	/** 客户端检查角色是否位于可用天赋设施范围内。 */
	UFUNCTION(BlueprintPure, Category="Talent|Building")
	bool Client_IsWithinAccessRange(const APawn* Pawn) const;

	/** 服务器校验工作台状态后转交天赋升级事务。 */
	ETalentTreeRequestResult Server_UpgradeTalent(ARobotPlayerState* PlayerState, FGameplayTag Node, int32 RequestId, int32& OutTargetLevel) const;
};

UCLASS(Blueprintable)
class ROBOT_API ATalentBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建天赋工作台根组件和交互组件。 */
	ATalentBuilding();

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Talent")
	TObjectPtr<USceneComponent> SceneRoot;

	/** 天赋工作台交互和配置校验组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Talent")
	TObjectPtr<UTalentBuildingComponent> TalentComponent;
};
