#include "CodexSaveGame.h"

#include "Robot/Core/Player/RobotPlayerIdentity.h"

namespace
{
	/** 校验图鉴保存的单件完整道具实例。 */
	bool IsCodexEntryValid(const FString& EntryKey, const FItemData& Entry)
	{
		if (EntryKey.IsEmpty() || Entry.ItemId != EntryKey || Entry.Count != 1)
		{
			return false;
		}
		for (const TPair<FGameplayTag, float>& Attribute : Entry.AttributeValues)
		{
			if (!Attribute.Key.IsValid() || !FMath::IsFinite(Attribute.Value) || Attribute.Value < 0.0f)
			{
				return false;
			}
		}
		return true;
	}
}

bool UCodexSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || Players.Num() > 100000)
	{
		return false;
	}
	for (const TPair<FString, FCodexWorldPlayerData>& PlayerPair : Players)
	{
		const FCodexWorldPlayerData& PlayerData = PlayerPair.Value;
		if (PlayerPair.Key.IsEmpty() || PlayerData.UserKey != PlayerPair.Key || PlayerData.PlayerName.Len() > 256
			|| PlayerData.Entries.Num() > 100000 || PlayerData.PendingTransactions.Num() > 10000)
		{
			return false;
		}
		for (const TPair<FString, FItemData>& EntryPair : PlayerData.Entries)
		{
			if (!IsCodexEntryValid(EntryPair.Key, EntryPair.Value))
			{
				return false;
			}
		}
		for (const TPair<FString, FCodexTransactionJournal>& JournalPair : PlayerData.PendingTransactions)
		{
			FGuid ParsedId;
			const FCodexTransactionJournal& Journal = JournalPair.Value;
			if (JournalPair.Key.IsEmpty() || Journal.TransactionId != JournalPair.Key || !Journal.UserId.IsValid()
				|| Journal.UserKey != PlayerPair.Key || RobotPlayerIdentity::MakeKey(Journal.UserId) != PlayerPair.Key
				|| Journal.InventorySlot < 0 || !IsCodexEntryValid(Journal.Entry.ItemId, Journal.Entry)
				|| !FGuid::Parse(Journal.TransactionId, ParsedId))
			{
				return false;
			}
		}
	}
	return true;
}
