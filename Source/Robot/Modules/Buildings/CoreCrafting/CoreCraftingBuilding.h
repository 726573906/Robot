#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"
#include "CoreCraftingBuilding.generated.h"

class USceneComponent;

/** 核心合成台组件；默认配方直接可用，其余配方由玩家个人图纸权限解锁。 */
UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API UCoreCraftingComponent : public UCraftingComponent
{
	GENERATED_BODY()

public:
	/** 创建核心合成组件并设置核心合成配方分组。 */
	UCoreCraftingComponent();

	/** 不需要图纸即可制作的配方 ID。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="CoreCrafting|Blueprint")
	TSet<FString> DefaultRecipeIds;
	/** 非默认配方 ID 到所需图纸道具 ID 的映射。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="CoreCrafting|Blueprint")
	TMap<FString, FString> RecipeBlueprintItemIds;

	/** 校验核心配方是否全部由默认权限或图纸权限覆盖。 */
	virtual bool ValidateConfiguration(FString& OutError) const override;
	/** 判断道具是否为本工作台配置的图纸。 */
	UFUNCTION(BlueprintPure, Category="CoreCrafting|Blueprint")
	bool IsBlueprintItemConfigured(const FString& BlueprintItemId) const;
	/** 判断玩家是否具备制作指定核心配方的个人权限。 */
	bool Server_IsRecipeUnlocked(const ARobotPlayerState* PlayerState, const FString& RecipeId) const;
	/** 客户端用查询到的个人图纸列表过滤默认和已解锁配方。 */
	UFUNCTION(BlueprintCallable, Category="CoreCrafting|Blueprint")
	void GetAvailableRecipesForBlueprints(const TArray<FString>& UnlockedBlueprintItemIds, TArray<FCraftingRecipeConfig>& OutRecipes) const;
	/** 返回当前玩家可使用的核心配方。 */
	void Server_GetAvailableRecipesForPlayer(const ARobotPlayerState* PlayerState, TArray<FCraftingRecipeConfig>& OutRecipes) const;
	/** 服务器再次校验玩家的默认配方或个人图纸权限后启动制作。 */
	virtual bool Server_StartCrafting(ARobotPlayerState* PlayerState, const FString& RecipeId) override;
};

/** 带个人图纸解锁权限的核心合成工作台。 */
UCLASS(Blueprintable)
class ROBOT_API ACoreCraftingBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	/** 创建核心合成建筑根组件和合成组件。 */
	ACoreCraftingBuilding();

	/** 建筑场景根组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoreCrafting")
	TObjectPtr<USceneComponent> SceneRoot;
	/** 核心合成与图纸校验组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="CoreCrafting")
	TObjectPtr<UCoreCraftingComponent> CoreCraftingComponent;
};
