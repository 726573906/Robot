#include "PetSaveGame.h"

bool UPetSaveGame::CanTriggerEvent(const FName EventId, const int64 NowUnixSeconds,
	const float CooldownSeconds) const
{
	if (EventId.IsNone() || NowUnixSeconds < 0 || !FMath::IsFinite(CooldownSeconds)
		|| CooldownSeconds < 0.0f)
	{
		return false;
	}
	const int64* LastTrigger = LastEventTriggerUnixSeconds.Find(EventId);
	return !LastTrigger || NowUnixSeconds >= *LastTrigger
		&& static_cast<double>(NowUnixSeconds - *LastTrigger) > static_cast<double>(CooldownSeconds);
}

bool UPetSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || LastEventTriggerUnixSeconds.Num() > 100000)
	{
		return false;
	}
	for (const TPair<FName, int64>& Pair : LastEventTriggerUnixSeconds)
	{
		if (Pair.Key.IsNone() || Pair.Value < 0)
		{
			return false;
		}
	}
	return true;
}
