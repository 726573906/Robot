#include "CharacterProfileSaveGame.h"

bool UCharacterProfileSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	if (!Profile.IsCreated())
	{
		return Profile.OwnerId.IsEmpty() && Profile.PlayerAccountId.IsEmpty() && Profile.CharacterName.IsEmpty()
			&& Profile.CreatedAtUnixSeconds == 0;
	}
	if (!Profile.HasServerPlayerId())
	{
		return false;
	}
	const FString Name = Profile.CharacterName.ToString();
	if (Name.IsEmpty() || Name.Len() > 24 || Name != Name.TrimStartAndEnd())
	{
		return false;
	}
	for (const TCHAR Character : Name)
	{
		if (FChar::IsControl(Character))
		{
			return false;
		}
	}
	return true;
}
