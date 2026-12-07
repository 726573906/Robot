#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "BankNPCInteractionComponent.generated.h"

class ARobotPlayerState;

/** 银行 NPC 的交互授权组件。 */
UCLASS(ClassGroup=(Shop), meta=(BlueprintSpawnableComponent))
class ROBOT_API UBankNPCInteractionComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Bank",
		meta=(ClampMin="50.0", ClampMax="1000.0"))
	float MaxAccessDistance = 500.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Bank",
		meta=(ClampMin="0.1", ClampMax="60.0"))
	float AuthorizationSeconds = 10.0f;

	UFUNCTION(BlueprintPure, Category="Bank")
	bool Client_CanOpen(const APawn* Pawn) const;
	bool Server_Authorize(ARobotPlayerState* PlayerState) const;
};
