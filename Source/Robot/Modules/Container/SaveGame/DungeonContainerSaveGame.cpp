#include "DungeonContainerSaveGame.h"

bool UDungeonContainerSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || DungeonStates.Num() > 100000)
	{
		return false;
	}
	for (const TPair<FString, FDungeonRefreshState>& Pair : DungeonStates)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.LastRefreshDay < 0
			|| Pair.Value.ContainerRefreshDays.Num() > 100000 || Pair.Value.PendingContainerIds.Num() > 100000)
		{
			return false;
		}
		for (const TPair<FString, int64>& Container : Pair.Value.ContainerRefreshDays)
		{
			if (Container.Key.IsEmpty() || Container.Value < 0)
			{
				return false;
			}
		}
		for (const FString& ContainerId : Pair.Value.PendingContainerIds)
		{
			if (ContainerId.IsEmpty()) return false;
		}
	}
	for (const TPair<FString, FDungeonContainerRefreshJournal>& Pair : PendingContainerRefreshes)
	{
		const FDungeonContainerRefreshJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.ContainerId != Pair.Key || Journal.DungeonId.IsEmpty()
			|| Journal.Day <= 0 || (Journal.bReplaceChestData
				&& Journal.ChestData.UniqueId != Journal.ContainerId))
		{
			return false;
		}
	}
	return true;
}
