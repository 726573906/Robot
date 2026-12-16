#include "PlantingSaveGame.h"

namespace
{
	/** 标志为真时，对应状态的 BuildingUniqueId 必须与非空日志键一致，避免损坏日志写入错误键。 */
	bool IsStateKeyValid(const FString& StateBuildingId, const FString& JournalBuildingId)
	{
		return !StateBuildingId.IsEmpty() && StateBuildingId == JournalBuildingId;
	}
}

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
		if ((Journal.Target != EPlantingTransactionTarget::Planter
			&& Journal.Target != EPlantingTransactionTarget::Hybridizer)
			|| (Journal.Phase != EPlantingTransactionPhase::Prepared
				&& Journal.Phase != EPlantingTransactionPhase::InventoryCommitted))
		{
			return false;
		}
		// 标志与对应状态必须成对一致，且状态的建筑键要等于日志键，防止恢复时写到错误建筑。
		if (Journal.Target == EPlantingTransactionTarget::Planter)
		{
			if (Journal.bPreviousStateExists
				&& !IsStateKeyValid(Journal.PreviousPlanterState.BuildingUniqueId, Journal.BuildingUniqueId)) return false;
			if (Journal.bCommittedStateExists
				&& !IsStateKeyValid(Journal.CommittedPlanterState.BuildingUniqueId, Journal.BuildingUniqueId)) return false;
		}
		else
		{
			if (Journal.bPreviousStateExists
				&& !IsStateKeyValid(Journal.PreviousHybridState.BuildingUniqueId, Journal.BuildingUniqueId)) return false;
			if (Journal.bCommittedStateExists
				&& !IsStateKeyValid(Journal.CommittedHybridState.BuildingUniqueId, Journal.BuildingUniqueId)) return false;
		}
	}
	return true;
}
