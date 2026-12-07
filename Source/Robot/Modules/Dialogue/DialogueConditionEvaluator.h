#pragma once

#include "CoreMinimal.h"
#include "RobotDialogueTypes.h"
#include "UObject/Object.h"
#include "DialogueConditionEvaluator.generated.h"

class ARobotPlayerState;
class UDialogueSaveGame;

/** 独立的服务器条件评估器；流程系统不直接读取背包或剧情存档结构。 */
UCLASS()
class ROBOT_API UDialogueConditionEvaluator : public UObject
{
	GENERATED_BODY()

public:
	bool Evaluate(const FDialogueConditionSet& Conditions, const ARobotPlayerState* PlayerState,
		const UDialogueSaveGame* SaveGame) const;
};

