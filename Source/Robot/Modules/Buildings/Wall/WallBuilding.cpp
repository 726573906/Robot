#include "WallBuilding.h"

#include "Components/SceneComponent.h"

AWallBuilding::AWallBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
}
