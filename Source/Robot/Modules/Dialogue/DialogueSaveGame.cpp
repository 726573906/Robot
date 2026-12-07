#include "DialogueSaveGame.h"

bool UDialogueSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || DialogueProgress.Num() > 4096) return false;
	for (const TPair<FName, FDialogueProgressRecord>& Pair : DialogueProgress)
	{
		if (Pair.Key.IsNone() || Pair.Value.UpdatedAtUnixSeconds < 0
			|| Pair.Value.RunSequence < 0
			|| Pair.Value.ExecutedActionKeys.Num() > 32768
			|| (Pair.Value.bCompleted && !Pair.Value.bTriggered)) return false;
		for (const FString& Key : Pair.Value.ExecutedActionKeys)
		{
			if (Key.IsEmpty() || Key.Len() > 512) return false;
		}
	}
	return true;
}

bool UDialogueSaveGame::IsTriggered(const FName DialogueId) const
{
	const FDialogueProgressRecord* Record = DialogueProgress.Find(DialogueId);
	return Record && Record->bTriggered;
}

bool UDialogueSaveGame::IsCompleted(const FName DialogueId) const
{
	const FDialogueProgressRecord* Record = DialogueProgress.Find(DialogueId);
	return Record && Record->bCompleted;
}

