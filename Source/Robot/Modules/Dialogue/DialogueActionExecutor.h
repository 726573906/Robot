#pragma once

#include "CoreMinimal.h"
#include "RobotDialogueTypes.h"
#include "UObject/Object.h"
#include "DialogueActionExecutor.generated.h"

class ARobotPlayerState;

using FDialogueActionExecutionCallback = TFunction<void(bool bSucceeded,
	const FString& TransactionId, const TArray<FString>& ExecutedKeys)>;

/** 把对话道具动作转换为背包批量事务，并提供稳定幂等键。 */
UCLASS()
class ROBOT_API UDialogueActionExecutor : public UObject
{
	GENERATED_BODY()

public:
	void Execute(ARobotPlayerState* PlayerState, FName DialogueId,
		const TArray<FResolvedDialogueAction>& Actions, const TSet<FString>& AlreadyExecuted,
		const FDialogueActionExecutionCallback& Callback) const;
};

