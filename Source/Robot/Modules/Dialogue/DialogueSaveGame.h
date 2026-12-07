#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "DialogueSaveGame.generated.h"

USTRUCT()
struct FDialogueProgressRecord
{
	GENERATED_BODY()

	UPROPERTY()
	FName CurrentNodeId;

	UPROPERTY()
	bool bTriggered = false;

	UPROPERTY()
	bool bCompleted = false;

	/** 当前或最近一次运行序号；确保可重复对话的道具事务彼此独立。 */
	UPROPERTY()
	int64 RunSequence = 0;

	/** 节点/选项道具动作的幂等键。 */
	UPROPERTY()
	TSet<FString> ExecutedActionKeys;

	UPROPERTY()
	int64 UpdatedAtUnixSeconds = 0;
};

/** 每个认证玩家独立保存的剧情进度和道具动作幂等记录。 */
UCLASS()
class ROBOT_API UDialogueSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FName, FDialogueProgressRecord> DialogueProgress;

	virtual bool ValidateSaveData() const override;
	bool IsTriggered(FName DialogueId) const;
	bool IsCompleted(FName DialogueId) const;
};

