#include "RobotPlayerIdentity.h"

FString RobotPlayerIdentity::MakeServerPlayerId()
{
	return FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
}

bool RobotPlayerIdentity::IsValidServerPlayerId(const FString& PlayerId)
{
	FGuid Parsed;
	return FGuid::Parse(PlayerId, Parsed) && Parsed.IsValid();
}

FString RobotPlayerIdentity::MakeKey(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid())
	{
		return FString();
	}

	if (UserId.IsV1())
	{
		const FName Type = UserId.GetType();
		return FString::Printf(TEXT("V1:%s:%s"),
			Type.IsNone() ? TEXT("Unknown") : *Type.ToString(), *UserId.ToString());
	}

	const UE::Online::EOnlineServices ServicesType = UserId.GetV2Unsafe().GetOnlineServicesType();
	return FString::Printf(TEXT("V2:%s:%s"), UE::Online::LexToString(ServicesType), *UserId.ToString());
}

bool RobotPlayerIdentity::Matches(const FUniqueNetIdRepl& Left, const FUniqueNetIdRepl& Right)
{
	return Left.IsValid() && Right.IsValid() && Left == Right;
}

namespace
{
	bool TryGetLegacyRawId(const FString& Key, FString& OutRawId)
	{
		if (Key.StartsWith(TEXT("V1:")))
		{
			const int32 SeparatorIndex = Key.Find(TEXT(":"), ESearchCase::CaseSensitive,
				ESearchDir::FromStart, 3);
			if (SeparatorIndex != INDEX_NONE)
			{
				OutRawId = Key.Mid(SeparatorIndex + 1);
				return true;
			}
		}
		else if (Key.StartsWith(TEXT("V2:")))
		{
			const int32 SeparatorIndex = Key.Find(TEXT(":"), ESearchCase::CaseSensitive,
				ESearchDir::FromStart, 3);
			OutRawId = SeparatorIndex == INDEX_NONE ? Key.Mid(3) : Key.Mid(SeparatorIndex + 1);
			return true;
		}
		return false;
	}
}

bool RobotPlayerIdentity::MatchesStoredKey(const FString& StoredKey, const FUniqueNetIdRepl& UserId)
{
	return UserId.IsValid()
		&& (StoredKey == MakeKey(UserId) || StoredKey == UserId.ToString());
}

bool RobotPlayerIdentity::StoredKeysMatch(const FString& Left, const FString& Right)
{
	if (Left == Right)
	{
		return true;
	}
	FString LeftRaw;
	FString RightRaw;
	const bool bLeftCanonical = TryGetLegacyRawId(Left, LeftRaw);
	const bool bRightCanonical = TryGetLegacyRawId(Right, RightRaw);
	if (bLeftCanonical && bRightCanonical)
	{
		// 两边都是新格式时必须完整相等，不能丢失身份提供方。
		return false;
	}
	return bLeftCanonical ? LeftRaw == Right : bRightCanonical && RightRaw == Left;
}
