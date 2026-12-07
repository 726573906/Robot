// Fill out your copyright notice in the Description page of Project Settings.


#include "CoreExtendUtil.h"

void UCoreExtendUtil::SetActorTag(AActor* Actor, FString TagKey, FString TagValue)
{
	if (IsValid(Actor))
	{
		bool bHas = false;
		const FName NewTag = FName(TagKey + ActorHyphen + TagValue);
		for (auto& Tag : Actor->Tags)
		{
			if (Tag.ToString().StartsWith(TagKey))
			{
				Tag = NewTag;
				bHas = true;
				break;
			}
		}
		if (!bHas)
		{
			Actor->Tags.Add(NewTag);
		}
	}
}

TArray<FIdCount> UCoreExtendUtil::ParseIdCountFromString(FString String, const int32 DefaultCount)
{
	return ParseIdCountFromStringArray(ParseStringArrayFromString(String), DefaultCount);
}

TArray<FString> UCoreExtendUtil::ParseStringArrayFromString(FString String)
{
	TArray<FString> Values;
	String.ParseIntoArray(Values,TEXT("|"));
	return Values;
}

TArray<FIdCount> UCoreExtendUtil::ParseIdCountFromStringArray(TArray<FString> StringArray, const int32 DefaultCount)
{
	TArray<FIdCount> IdCounts;
	for (const FString& Str : StringArray)
	{
		FIdCount IdCount;
		IdCount.Count = DefaultCount;
		FString Key, Value;
		if (Str.Find(":") > INDEX_NONE)
		{
			Str.Split(TEXT(":"), &Key, &Value);
			IdCount.Count = FCString::Atoi64(*Value);
		}
		else
		{
			Key = Str;
		}
		IdCount.Id = Key;
		IdCounts.Add(IdCount);
	}
	return IdCounts;
}
