#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "PurificationInteractionComponent.generated.h"

class ARobotPlayerState;

/** 净化区域的服务器校验组件；实际提交 RPC 由玩家自己的任务组件承载。 */
UCLASS(ClassGroup=(Task), meta=(BlueprintSpawnableComponent))
class ROBOT_API UPurificationInteractionComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Task|Purification")
	FName PurificationId = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Task|Purification|Security",
		meta=(ClampMin="50.0", ClampMax="5000.0"))
	float MaxAccessDistance = 300.0f;

	bool Server_CanInteract(const ARobotPlayerState* PlayerState) const;
	FName GetPurificationId() const { return PurificationId; }
};
