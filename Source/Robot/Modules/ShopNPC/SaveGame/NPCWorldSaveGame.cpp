#include "NPCWorldSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"

bool UNPCWorldSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData()) return false;
	for (const TPair<FString, FNPCWorldSaveData>& Pair : NPCStates)
	{
		if (Pair.Key.IsEmpty() || !RobotSaveDataValidation::IsTransformValid(Pair.Value.Transform))
		{
			return false;
		}
	}
	return true;
}
