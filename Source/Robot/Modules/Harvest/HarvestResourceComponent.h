#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "HarvestResourceComponent.generated.h"

class ARobotPlayerState;

UCLASS(ClassGroup=(Harvest), meta=(BlueprintSpawnableComponent))
class ROBOT_API UHarvestResourceComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Harvest")
	FString ResourceInstanceId;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Harvest")
	FString RewardKey;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Harvest", meta=(ClampMin="1", ClampMax="100"))
	int32 GrantCount = 1;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Harvest",
		meta=(ClampMin="50.0", ClampMax="5000.0"))
	float MaxAccessDistance = 400.0f;

	/** 客户端检查当前角色是否可与资源点交互。 */
	UFUNCTION(BlueprintPure, Category="Harvest")
	bool Client_CanInteract(const APawn* Pawn) const;

	bool Server_GrantToPlayer(ARobotPlayerState* PlayerState) const;
};
