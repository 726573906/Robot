#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "DialogueInteractionComponent.generated.h"

/** 把场景 NPC、道具或触发器绑定到一个对话分组。 */
UCLASS(ClassGroup=(Dialogue), meta=(BlueprintSpawnableComponent))
class ROBOT_API UDialogueInteractionComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	FName GroupId;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue|Security",
		meta=(ClampMin="50.0", ClampMax="5000.0"))
	float MaxAccessDistance = 300.0f;

	UFUNCTION(BlueprintPure, Category="Dialogue")
	bool Client_CanStart(const APawn* Pawn) const;

	bool Server_CanStart(const APawn* Pawn) const;
	FName GetGroupId() const { return GroupId; }
};

