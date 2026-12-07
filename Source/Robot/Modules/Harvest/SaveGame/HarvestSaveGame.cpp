#include "HarvestSaveGame.h"

bool UHarvestSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	for (const TPair<FString, FHarvestResourceSaveData>& Pair : Resources)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.RemainingUses < 0
			|| Pair.Value.RespawnAtUnixSeconds < 0)
		{
			return false;
		}
	}
	for (const TPair<FString, FHarvestTransactionJournal>& Pair : PendingTransactions)
	{
		FGuid TransactionGuid;
		const FHarvestTransactionJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key
			|| !FGuid::Parse(Pair.Key, TransactionGuid) || Journal.UserKey.IsEmpty()
			|| Journal.ResourceKey.IsEmpty() || Journal.RewardItemId.IsEmpty()
			|| Journal.RewardCount <= 0 || Journal.TargetSlot < 0
			|| Journal.PreviousResourceState.RemainingUses < 0
			|| Journal.PreviousResourceState.RespawnAtUnixSeconds < 0
			|| Journal.CommittedResourceState.RemainingUses < 0
			|| Journal.CommittedResourceState.RespawnAtUnixSeconds < 0
			|| static_cast<uint8>(Journal.Phase)
				> static_cast<uint8>(EHarvestTransactionPhase::InventoryCommitted))
		{
			return false;
		}
	}
	return true;
}
