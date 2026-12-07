#include "DialogueConditionEvaluator.h"

#include "DialogueSaveGame.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/InventoryComponent.h"

bool UDialogueConditionEvaluator::Evaluate(const FDialogueConditionSet& Conditions,
	const ARobotPlayerState* PlayerState, const UDialogueSaveGame* SaveGame) const
{
	if (!PlayerState || !SaveGame) return false;
	const UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	for (const FDialogueItemRequirement& Requirement : Conditions.RequiredItems)
	{
		if (!Inventory || Requirement.ItemId.IsEmpty() || Requirement.Count <= 0
			|| Inventory->Server_GetItemCount(Requirement.ItemId) < Requirement.Count)
		{
			return false;
		}
	}
	for (const FName DialogueId : Conditions.RequiredCompletedDialogueIds)
	{
		if (DialogueId.IsNone() || !SaveGame->IsCompleted(DialogueId)) return false;
	}
	for (const FName DialogueId : Conditions.RequiredTriggeredDialogueIds)
	{
		if (DialogueId.IsNone() || !SaveGame->IsTriggered(DialogueId)) return false;
	}
	return true;
}

