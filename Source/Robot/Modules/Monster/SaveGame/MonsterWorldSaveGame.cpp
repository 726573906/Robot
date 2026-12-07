#include "MonsterWorldSaveGame.h"

#include "Robot/Core/SaveGame/SaveDataValidation.h"

bool UMonsterWorldSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData()) return false;
	for (const TPair<FName, FMonsterWorldSaveData>& Pair : Spawns)
	{
		const FMonsterWorldSaveData& Data = Pair.Value;
		if (Pair.Key.IsNone() || Data.SpawnId != Pair.Key || Data.MonsterId.IsNone()
			|| !RobotSaveDataValidation::IsTransformValid(Data.Transform)
			|| (Data.bCorpseActive && !RobotSaveDataValidation::IsTransformValid(Data.CorpseTransform))
			|| Data.NextRespawnUnixSeconds < 0)
		{
			return false;
		}
		for (const TPair<FGameplayTag, float>& Attribute : Data.CurrentAttributes)
		{
			if (!Attribute.Key.IsValid() || !FMath::IsFinite(Attribute.Value) || Attribute.Value < 0.0f) return false;
		}
	}
	return true;
}
