#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "TaskNPCInteractionComponent.generated.h"

class ARobotPlayerState;

/** 可选挂载到任务 NPC；任务请求仍由玩家自己的 TaskComponent RPC 发起。 */
UCLASS(ClassGroup=(Task), meta=(BlueprintSpawnableComponent))
class ROBOT_API UTaskNPCInteractionComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Task|NPC")
	FName NPCId = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Task|NPC")
	FName NPCGroupId = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Task|NPC|Security", meta=(ClampMin="50.0", ClampMax="5000.0"))
	float MaxAccessDistance = 300.0f;

	bool Server_CanInteract(const ARobotPlayerState* PlayerState) const;
	FName GetNPCId() const { return NPCId; }
	FName GetNPCGroupId() const { return NPCGroupId; }
};
