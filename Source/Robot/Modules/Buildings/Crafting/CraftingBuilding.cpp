#include "CraftingBuilding.h"

#include "Components/SceneComponent.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"

ACraftingBuilding::ACraftingBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	CraftingComponent = CreateDefaultSubobject<UCraftingComponent>(TEXT("CraftingComponent"));
	CraftingComponent->SetIsReplicated(true);
}
