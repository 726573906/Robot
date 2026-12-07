#include "RandomEventBoxSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"

bool URandomEventBoxSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || Boxes.Num() > 100000)
	{
		return false;
	}
	for (const TPair<FString, FRandomEventBoxWorldState>& Pair : Boxes)
	{
		const FRandomEventBoxWorldState& State = Pair.Value;
		if (Pair.Key.IsEmpty() || State.BoxId != Pair.Key
			|| !FMath::IsFinite(State.LastTriggerGameTime) || State.LastTriggerGameTime < -1.0
			|| !FMath::IsFinite(State.DropSpawnGameTime) || State.DropSpawnGameTime < -1.0
			|| (State.bDropActive && !RobotSaveDataValidation::IsTransformValid(State.DropTransform)))
		{
			return false;
		}
	}
	return true;
}
