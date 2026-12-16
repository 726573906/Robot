#include "PlantingSaveGame.h"
bool UPlantingSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || Planters.Num() > 100000 || Hybridizers.Num() > 100000
		|| PendingTransactions.Num() > 100000) return false;
	for (const auto& P : Planters) if (P.Key.IsEmpty() || P.Value.BuildingUniqueId != P.Key || P.Value.Seed.ItemId.IsEmpty() || P.Value.ReadyUnixSeconds < P.Value.StartUnixSeconds) return false;
	for (const auto& P : Hybridizers) if (P.Key.IsEmpty() || P.Value.BuildingUniqueId != P.Key || (P.Value.bRunning && (P.Value.SeedA.ItemId.IsEmpty() || P.Value.SeedB.ItemId.IsEmpty()))) return false;
	for (const auto& P : PendingTransactions)
	{
		const FPlantingTransactionJournal& Journal = P.Value;
		if (P.Key.IsEmpty() || Journal.TransactionId != P.Key || Journal.UserKey.IsEmpty()
			|| Journal.BuildingUniqueId.IsEmpty() || Journal.InventorySlot < 0
			|| Journal.InventoryChange.ItemId.IsEmpty() || Journal.InventoryChange.Count == 0)
		{
			return false;
		}
	}
	return true;
}
