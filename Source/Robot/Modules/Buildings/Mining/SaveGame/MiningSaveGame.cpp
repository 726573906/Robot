#include "MiningSaveGame.h"

bool UMiningSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || Buildings.Num() > 100000 || PendingClaims.Num() > 100000 || PendingRemovalBuildingIds.Num() > 100000)
	{
		return false;
	}
	for (const TPair<FString, FMiningBuildingState>& Pair : Buildings)
	{
		const FMiningBuildingState& State = Pair.Value;
		if (Pair.Key.IsEmpty() || State.BuildingUniqueId != Pair.Key || State.MineralType.IsNone()
			|| State.LastUpdateUnixSeconds < 0 || State.PendingOutputCount < 0 || State.Durability < 0)
		{
			return false;
		}
	}
	for (const TPair<FString, FMiningClaimJournal>& Pair : PendingClaims)
	{
		FGuid ParsedId;
		const FMiningClaimJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || !Journal.UserId.IsValid()
			|| Journal.BuildingUniqueId.IsEmpty() || Journal.InventorySlot < 0
			|| Journal.ResultItemId.IsEmpty() || Journal.ClaimCount <= 0
			|| Journal.DurabilityCostPerItem <= 0 || !FGuid::Parse(Journal.TransactionId, ParsedId)
			|| Journal.OriginalState.BuildingUniqueId != Journal.BuildingUniqueId
			|| Journal.OriginalState.MineralType.IsNone()
			|| Journal.OriginalState.PendingOutputCount < Journal.ClaimCount
			|| Journal.ClaimCount > Journal.OriginalState.Durability / Journal.DurabilityCostPerItem)
		{
			return false;
		}
	}
	for (const FString& BuildingUniqueId : PendingRemovalBuildingIds)
	{
		if (BuildingUniqueId.IsEmpty() || !Buildings.Contains(BuildingUniqueId))
		{
			return false;
		}
	}
	return true;
}
