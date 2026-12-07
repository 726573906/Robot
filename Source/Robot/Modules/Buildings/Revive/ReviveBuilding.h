#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "ReviveBuilding.generated.h"

class USceneComponent;

/** 手动复活位置配置组件。 */
UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API UReviveBuildingComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	/** 创建只负责复活点配置的无 Tick 复制组件。 */
	UReviveBuildingComponent();

	/** 复活坐标相对建筑坐标的偏移。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Revive", meta=(MakeEditWidget))
	FVector ReviveLocationOffset = FVector(0.0f, 0.0f, 100.0f);
	/** 复活朝向相对建筑朝向的偏移。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Revive")
	FRotator ReviveRotationOffset = FRotator::ZeroRotator;

	/** 校验相对位置和相对旋转均为有限值。 */
	bool ValidateConfiguration(FString& OutError) const;
	/** 返回该工作台的世界复活坐标。 */
	UFUNCTION(BlueprintPure, Category="Revive")
	FTransform GetReviveTransform() const;
	/** 根据未流送建筑的世界变换计算同一份复活坐标。 */
	FTransform GetReviveTransformForBuildingTransform(const FTransform& BuildingTransform) const;
};

/** 玩家主动复活使用的建筑坐标入口；世界没有可用工作台时由调用方回退至 PlayerStart。 */
UCLASS(Blueprintable)
class ROBOT_API AReviveBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建复活建筑根组件和复活点配置组件。 */
	AReviveBuilding();

	/** 在服务器世界存档中寻找离参考位置最近的已完成复活工作台，包含尚未流送的建筑。 */
	static bool FindServerReviveTransform(const UWorld* World, const FVector& ReferenceLocation, FTransform& OutTransform);

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Revive")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 复活坐标配置组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Revive")
	TObjectPtr<UReviveBuildingComponent> ReviveComponent;
};
