#include "CoreCraftingBuilding.h"

#include "CoreBlueprintSubsystem.h"
#include "Components/SceneComponent.h"
#include "Robot/Core/Player/RobotPlayerState.h"

UCoreCraftingComponent::UCoreCraftingComponent()
{
	CraftingGroup = TEXT("CoreCrafting");
	CraftingInventorySize = 40;
}

bool UCoreCraftingComponent::ValidateConfiguration(FString& OutError) const
{
	if (!Super::ValidateConfiguration(OutError))
	{
		return false;
	}
	TArray<FCraftingRecipeConfig> Recipes;
	GetAvailableRecipes(Recipes);
	if (Recipes.IsEmpty())
	{
		OutError = TEXT("CoreCrafting 分组没有有效配方，或 RobotCraftingConfigDataAsset 尚未配置。");
		return false;
	}
	TSet<FString> ConfiguredRecipeIds;
	for (const FCraftingRecipeConfig& Recipe : Recipes)
	{
		ConfiguredRecipeIds.Add(Recipe.Id);
		if (!DefaultRecipeIds.Contains(Recipe.Id))
		{
			const FString* BlueprintItemId = RecipeBlueprintItemIds.Find(Recipe.Id);
			if (!BlueprintItemId || BlueprintItemId->IsEmpty())
			{
				OutError = FString::Printf(TEXT("核心配方 %s 未配置默认权限或图纸道具。"), *Recipe.Id);
				return false;
			}
		}
	}
	for (const FString& DefaultRecipeId : DefaultRecipeIds)
	{
		if (DefaultRecipeId.IsEmpty() || !ConfiguredRecipeIds.Contains(DefaultRecipeId))
		{
			OutError = FString::Printf(TEXT("默认核心配方不存在：%s。"), *DefaultRecipeId);
			return false;
		}
	}
	for (const TPair<FString, FString>& Pair : RecipeBlueprintItemIds)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.IsEmpty() || !ConfiguredRecipeIds.Contains(Pair.Key))
		{
			OutError = FString::Printf(TEXT("核心图纸映射无效：Recipe=%s BlueprintItem=%s。"), *Pair.Key, *Pair.Value);
			return false;
		}
	}
	return true;
}

bool UCoreCraftingComponent::IsBlueprintItemConfigured(const FString& BlueprintItemId) const
{
	return !BlueprintItemId.IsEmpty() && RecipeBlueprintItemIds.FindKey(BlueprintItemId) != nullptr;
}

bool UCoreCraftingComponent::Server_IsRecipeUnlocked(const ARobotPlayerState* PlayerState,
	const FString& RecipeId) const
{
	if (!PlayerState || RecipeId.IsEmpty())
	{
		return false;
	}
	if (DefaultRecipeIds.Contains(RecipeId))
	{
		return true;
	}
	const FString* BlueprintItemId = RecipeBlueprintItemIds.Find(RecipeId);
	const UCoreBlueprintSubsystem* BlueprintSubsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCoreBlueprintSubsystem>() : nullptr;
	return BlueprintItemId && BlueprintSubsystem
		&& BlueprintSubsystem->IsBlueprintUnlocked(PlayerState->GetUniqueId(), *BlueprintItemId);
}

void UCoreCraftingComponent::GetAvailableRecipesForBlueprints(
	const TArray<FString>& UnlockedBlueprintItemIds, TArray<FCraftingRecipeConfig>& OutRecipes) const
{
	TArray<FCraftingRecipeConfig> GroupRecipes;
	GetAvailableRecipes(GroupRecipes);
	TSet<FString> UnlockedBlueprints;
	for (const FString& BlueprintItemId : UnlockedBlueprintItemIds)
	{
		if (!BlueprintItemId.IsEmpty()) UnlockedBlueprints.Add(BlueprintItemId);
	}
	OutRecipes.Reset();
	for (const FCraftingRecipeConfig& Recipe : GroupRecipes)
	{
		const FString* RequiredBlueprint = RecipeBlueprintItemIds.Find(Recipe.Id);
		if (DefaultRecipeIds.Contains(Recipe.Id)
			|| (RequiredBlueprint && UnlockedBlueprints.Contains(*RequiredBlueprint)))
		{
			OutRecipes.Add(Recipe);
		}
	}
}

void UCoreCraftingComponent::Server_GetAvailableRecipesForPlayer(const ARobotPlayerState* PlayerState,
	TArray<FCraftingRecipeConfig>& OutRecipes) const
{
	TArray<FString> UnlockedBlueprints;
	const UCoreBlueprintSubsystem* BlueprintSubsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCoreBlueprintSubsystem>() : nullptr;
	if (BlueprintSubsystem && PlayerState)
	{
		BlueprintSubsystem->GetUnlockedBlueprints(PlayerState->GetUniqueId(), UnlockedBlueprints);
	}
	GetAvailableRecipesForBlueprints(UnlockedBlueprints, OutRecipes);
}

bool UCoreCraftingComponent::Server_StartCrafting(ARobotPlayerState* PlayerState, const FString& RecipeId)
{
	return Server_IsRecipeUnlocked(PlayerState, RecipeId)
		&& Super::Server_StartCrafting(PlayerState, RecipeId);
}

ACoreCraftingBuilding::ACoreCraftingBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	CoreCraftingComponent = CreateDefaultSubobject<UCoreCraftingComponent>(TEXT("CoreCraftingComponent"));
	CoreCraftingComponent->SetIsReplicated(true);
}
