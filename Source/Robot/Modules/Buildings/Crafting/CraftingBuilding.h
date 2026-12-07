#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "CraftingBuilding.generated.h"

class UCraftingComponent;
class USceneComponent;

UCLASS(Blueprintable)
class ROBOT_API ACraftingBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	ACraftingBuilding();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Crafting")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Crafting")
	TObjectPtr<UCraftingComponent> CraftingComponent;
};
