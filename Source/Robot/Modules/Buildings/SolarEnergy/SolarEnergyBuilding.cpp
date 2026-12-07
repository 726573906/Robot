#include "SolarEnergyBuilding.h"

#include "Components/SceneComponent.h"

USolarEnergyComponent::USolarEnergyComponent()
{
	CraftingGroup = TEXT("SolarEnergy");
	CraftingInventorySize = 30;
}

bool USolarEnergyComponent::ValidateConfiguration(FString& OutError) const
{
	if (!Super::ValidateConfiguration(OutError))
	{
		return false;
	}
	TArray<FCraftingRecipeConfig> Recipes;
	GetAvailableRecipes(Recipes);
	if (Recipes.IsEmpty())
	{
		OutError = TEXT("SolarEnergy 分组没有有效配方，或 RobotCraftingConfigDataAsset 尚未配置。");
		return false;
	}
	return true;
}

ASolarEnergyBuilding::ASolarEnergyBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	SolarEnergyComponent = CreateDefaultSubobject<USolarEnergyComponent>(TEXT("SolarEnergyComponent"));
	SolarEnergyComponent->SetIsReplicated(true);
}
