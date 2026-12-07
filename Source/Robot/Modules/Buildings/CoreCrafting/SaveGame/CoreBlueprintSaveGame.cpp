#include "CoreBlueprintSaveGame.h"

bool UCoreBlueprintSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || UnlockedBlueprintItemIds.Num() > 10000
		|| PendingTransactions.Num() > 10000)
	{
		return false;
	}
	for (const FString& BlueprintItemId : UnlockedBlueprintItemIds)
	{
		if (BlueprintItemId.IsEmpty())
		{
			return false;
		}
	}
	for (const TPair<FString, FCoreBlueprintTransactionJournal>& Pair : PendingTransactions)
	{
		FGuid ParsedId;
		const FCoreBlueprintTransactionJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || Journal.BlueprintItemId.IsEmpty()
			|| Journal.InventorySlot < 0 || !FGuid::Parse(Journal.TransactionId, ParsedId))
		{
			return false;
		}
	}
	return true;
}
