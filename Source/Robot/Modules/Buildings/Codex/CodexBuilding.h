#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "CodexBuilding.generated.h"

class USceneComponent;

/** 图鉴工作台的距离校验和可提交道具配置。 */
UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API UCodexBuildingComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	/** 创建图鉴工作台交互组件。 */
	UCodexBuildingComponent();

	/** 工作台最大交互距离。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Codex|Security",
		meta=(ClampMin="50.0", ClampMax="1000.0"))
	float MaxAccessDistance = 300.0f;
	/** 允许提交的道具 ID；为空时允许所有非空道具。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Codex|Config")
	TSet<FString> AllowedItemIds;

	/** 校验交互距离和可提交道具白名单。 */
	bool ValidateConfiguration(FString& OutError) const;
	/** 判断指定道具是否可写入图鉴。 */
	UFUNCTION(BlueprintPure, Category="Codex")
	bool IsItemAllowed(const FString& ItemId) const;
	/** 客户端范围预检。 */
	UFUNCTION(BlueprintPure, Category="Codex")
	bool Client_IsWithinAccessRange(const APawn* Pawn) const;
	/** 服务器范围和建筑状态权威校验。 */
	bool Server_IsWithinAccessRange(const APawn* Pawn) const;
};

/** 所有玩家可查看、只能编辑本人图鉴的工作台。 */
UCLASS(Blueprintable)
class ROBOT_API ACodexBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建图鉴建筑根组件和交互组件。 */
	ACodexBuilding();

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Codex")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 图鉴交互组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Codex")
	TObjectPtr<UCodexBuildingComponent> CodexComponent;
};
