#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "PetAIController.generated.h"

/** 服务端宠物跟随 AI：移动到玩家附近，静止后停下，距离过远直接传送。 */
UCLASS()
class ROBOT_API APetAIController : public AAIController
{
	GENERATED_BODY()

public:
	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;

protected:
	virtual void UpdateFollow();
	FTimerHandle FollowTimer;
};
