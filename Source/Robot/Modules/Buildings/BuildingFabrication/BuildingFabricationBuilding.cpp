#include "BuildingFabricationBuilding.h"

#include "Components/SceneComponent.h"
#include "Robot/Modules/Buildings/AttributeRepair/AttributeRepairBuilding.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Buildings/BuildingRecycler/BuildingRecyclerBuilding.h"
#include "Robot/Modules/Buildings/Codex/CodexBuilding.h"
#include "Robot/Modules/Buildings/CoreCrafting/CoreCraftingBuilding.h"
#include "Robot/Modules/Buildings/CoreRepair/CoreRepairBuilding.h"
#include "Robot/Modules/Buildings/Mining/MiningBuilding.h"
#include "Robot/Modules/Buildings/Revive/ReviveBuilding.h"
#include "Robot/Modules/Buildings/SolarEnergy/SolarEnergyBuilding.h"
#include "Robot/Modules/Buildings/Talent/TalentBuilding.h"
#include "Robot/Modules/Buildings/Wall/WallBuilding.h"

UBuildingFabricationComponent::UBuildingFabricationComponent()
{
	CraftingGroup = TEXT("BuildingFabrication");
	CraftingInventorySize = 60;
}

bool UBuildingFabricationComponent::ValidateConfiguration(FString& OutError) const
{
	if (!Super::ValidateConfiguration(OutError))
	{
		return false;
	}
	if (CraftableBuildingItemIds.IsEmpty())
	{
		OutError = TEXT("CraftableBuildingItemIds 必须配置需求中的全部目标建筑道具。");
		return false;
	}
	TArray<FCraftingRecipeConfig> Recipes;
	GetAvailableRecipes(Recipes);
	if (Recipes.IsEmpty())
	{
		OutError = TEXT("BuildingFabrication 分组没有有效配方，或 RobotCraftingConfigDataAsset 尚未配置。");
		return false;
	}
	const UBuildingManagerSubsystem* BuildingManager = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!BuildingManager)
	{
		OutError = TEXT("建筑管理子系统尚未就绪。");
		return false;
	}
	TSet<FString> RecipeResultIds;
	for (const FCraftingRecipeConfig& Recipe : Recipes)
	{
		if (!CraftableBuildingItemIds.Contains(Recipe.Result.ItemId) || !BuildingManager->IsBuildingItemConfigured(Recipe.Result.ItemId))
		{
			OutError = FString::Printf(TEXT("建筑制造配方 %s 的产物 %s 不在目标集合中或缺少建筑配置。"), *Recipe.Id, *Recipe.Result.ItemId);
			return false;
		}
		RecipeResultIds.Add(Recipe.Result.ItemId);
	}
	for (const FString& BuildingItemId : CraftableBuildingItemIds)
	{
		if (BuildingItemId.IsEmpty() || !BuildingManager->IsBuildingItemConfigured(BuildingItemId) || !RecipeResultIds.Contains(BuildingItemId))
		{
			OutError = FString::Printf(TEXT("目标建筑 %s 缺少建筑配置或制造配方。"), *BuildingItemId);
			return false;
		}
	}
	const TArray<TSubclassOf<ABaseBuilding>> RequiredBuildingClasses = {ATalentBuilding::StaticClass(), ACoreRepairBuilding::StaticClass(), APlayerAttributeRepairBuilding::StaticClass(), AReviveBuilding::StaticClass(), ACoreCraftingBuilding::StaticClass(), ACodexBuilding::StaticClass(), ASolarEnergyBuilding::StaticClass(), AMiningBuilding::StaticClass(), ABuildingRecyclerBuilding::StaticClass(), AWallBuilding::StaticClass()};
	for (const TSubclassOf<ABaseBuilding> RequiredBuildingClass : RequiredBuildingClasses)
	{
		bool bHasConfiguredBuilding = false;
		for (const FString& BuildingItemId : CraftableBuildingItemIds)
		{
			if (BuildingManager->IsBuildingItemConfiguredAsClass(BuildingItemId, RequiredBuildingClass))
			{
				bHasConfiguredBuilding = true;
				break;
			}
		}
		if (!bHasConfiguredBuilding)
		{
			OutError = FString::Printf(TEXT("建筑制造目标集合缺少建筑类型：%s。"), *GetNameSafe(RequiredBuildingClass));
			return false;
		}
	}
	return true;
}

bool UBuildingFabricationComponent::Server_StartCrafting(ARobotPlayerState* PlayerState, const FString& RecipeId)
{
	FString ConfigurationError;
	if (!ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	TArray<FCraftingRecipeConfig> Recipes;
	GetAvailableRecipes(Recipes);
	const FCraftingRecipeConfig* Recipe = Recipes.FindByPredicate([&RecipeId](const FCraftingRecipeConfig& Entry)
	{
		return Entry.Id == RecipeId;
	});
	const UBuildingManagerSubsystem* BuildingManager = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!Recipe || !BuildingManager || !BuildingManager->IsBuildingItemConfigured(Recipe->Result.ItemId) || !CraftableBuildingItemIds.Contains(Recipe->Result.ItemId))
	{
		return false;
	}
	return Super::Server_StartCrafting(PlayerState, RecipeId);
}

ABuildingFabricationBuilding::ABuildingFabricationBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	FabricationComponent = CreateDefaultSubobject<UBuildingFabricationComponent>(TEXT("FabricationComponent"));
	FabricationComponent->SetIsReplicated(true);
}
