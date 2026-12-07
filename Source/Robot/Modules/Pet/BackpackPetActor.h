#pragma once

#include "PetActor.h"
#include "BackpackPetActor.generated.h"

class UPetStorageComponent;

/** 普通宠物子类：携带固定 25 格、可被所有玩家访问的宠物仓库。 */
UCLASS(Blueprintable)
class ROBOT_API ABackpackPetActor : public APetActor
{
	GENERATED_BODY()

public:
	ABackpackPetActor();
	virtual void InitializePet(const FString& InPetId, int32 InCoreSlotIndex,
		const FPetConfig& InConfig, ARobotPlayerState* InPlayerState) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pet|Storage")
	TObjectPtr<UPetStorageComponent> PetStorage;
};
