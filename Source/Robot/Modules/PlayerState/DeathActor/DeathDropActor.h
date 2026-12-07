
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Storage/StorageActor.h"
#include "DeathDropActor.generated.h"

UCLASS(Blueprintable)
class ROBOT_API ADeathDropActor : public AStorageActor
{
	GENERATED_BODY()

public:
	ADeathDropActor();
	virtual bool CanInteractWithBuilding() const override { return true; }

protected:
	virtual void BeginPlay() override;

public:
	virtual void Tick(float DeltaTime) override;
};
