#include "MechanismSaveGame.h"

bool UMechanismSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}

	for (const TPair<FString, EGameMechanismState>& Pair : MechanismStates)
	{
		if (Pair.Key.IsEmpty())
		{
			return false;
		}
	}
	return true;
}