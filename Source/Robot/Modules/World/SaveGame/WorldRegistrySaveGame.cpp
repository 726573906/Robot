#include "WorldRegistrySaveGame.h"

bool UWorldRegistrySaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || Worlds.Num() > 4096)
	{
		return false;
	}
	TSet<FString> WorldIds;
	for (const FRobotWorldInfo& World : Worlds)
	{
		FGuid ParsedId;
		const FString Name = World.WorldName.TrimStartAndEnd();
		if (!FGuid::Parse(World.WorldId, ParsedId) || WorldIds.Contains(World.WorldId)
			|| Name.IsEmpty() || Name.Len() > 64 || Name != World.WorldName
			|| World.CreatorUserKey.IsEmpty() || World.CreatorUserKey.Len() > 256
			|| (!World.CreatorUserKey.StartsWith(TEXT("V1:"))
				&& !World.CreatorUserKey.StartsWith(TEXT("V2:")))
			|| !World.MapId.IsValid() || World.MaxPlayerCount < 1 || World.MaxPlayerCount > 128
			|| World.CreatedAtUnixSeconds <= 0)
		{
			return false;
		}
		if (!World.CreatorPlayerAccountId.IsEmpty())
		{
			FGuid ParsedPlayerId;
			if (!FGuid::Parse(World.CreatorPlayerAccountId, ParsedPlayerId) || !ParsedPlayerId.IsValid())
			{
				return false;
			}
		}
		WorldIds.Add(World.WorldId);
	}
	return true;
}
