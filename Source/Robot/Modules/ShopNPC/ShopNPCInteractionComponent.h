#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "ShopNPCInteractionComponent.generated.h"

class ARobotPlayerState;

UCLASS(ClassGroup=(Shop), meta=(BlueprintSpawnableComponent))
class ROBOT_API UShopNPCInteractionComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Shop")
	FName NPCId;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Shop",
		meta=(ClampMin="50.0", ClampMax="1000.0"))
	float MaxAccessDistance = 500.0f;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Shop",
		meta=(ClampMin="0.1", ClampMax="60.0"))
	float AuthorizationSeconds = 10.0f;

	/** 客户端检查当前角色是否可以打开该商店。 */
	UFUNCTION(BlueprintPure, Category="Shop")
	bool Client_CanOpen(const APawn* Pawn) const;

	bool Server_Authorize(ARobotPlayerState* PlayerState) const;
};
