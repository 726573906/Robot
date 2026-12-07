// Fill out your copyright notice in the Description page of Project Settings.

#include "TalentTreeConfig.h"

#include "Robot/Modules/Items/Data/IdCount.h"
#include "Robot/Utility/CoreExtendUtil.h"

bool FTalentTreeConfig::ParseNeedItems(TArray<FIdCount>& OutItems) const
{
	OutItems.Reset();
	if (NeedItem.TrimStartAndEnd().IsEmpty())
	{
		return true;
	}

	TMap<FString, int64> Totals;
	const TArray<FIdCount> ParsedItems = UCoreExtendUtil::ParseIdCountFromString(NeedItem);
	if (ParsedItems.IsEmpty())
	{
		return false;
	}
	for (const FIdCount& ParsedItem : ParsedItems)
	{
		const FString ItemId = ParsedItem.Id.TrimStartAndEnd();
		if (ItemId.IsEmpty() || ParsedItem.Count <= 0)
		{
			return false;
		}
		int64& Total = Totals.FindOrAdd(ItemId);
		if (Total > MAX_int64 - ParsedItem.Count)
		{
			return false;
		}
		Total += ParsedItem.Count;
	}

	for (const TPair<FString, int64>& Pair : Totals)
	{
		FIdCount& Item = OutItems.AddDefaulted_GetRef();
		Item.Id = Pair.Key;
		Item.Count = Pair.Value;
	}
	OutItems.Sort([](const FIdCount& Left, const FIdCount& Right)
	{
		return Left.Id < Right.Id;
	});
	return true;
}
