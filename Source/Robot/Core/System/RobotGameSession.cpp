// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotGameSession.h"

#include "GameFramework/PlayerState.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"

ARobotGameSession::ARobotGameSession()
{
	PrimaryActorTick.bCanEverTick = false;
}

ERobotWorldKickResult ARobotGameSession::KickPlayerByPlayerAccountId(APlayerController* RequestingPlayer, const FString& TargetPlayerAccountId, const FText& KickReason)
{
	if (!HasAuthority() || !IsKickAuthorized(RequestingPlayer))
	{
		return ERobotWorldKickResult::NotAuthorized;
	}
	if (!RobotPlayerIdentity::IsValidServerPlayerId(TargetPlayerAccountId))
	{
		return ERobotWorldKickResult::InvalidTarget;
	}

	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* TargetPlayer = It->Get();
		if (!IsValid(TargetPlayer) || !IsValid(TargetPlayer->PlayerState))
		{
			continue;
		}

		const FUniqueNetIdRepl& TargetId = TargetPlayer->PlayerState->GetUniqueId();
		const ARobotPlayerState* TargetRobotState = Cast<ARobotPlayerState>(TargetPlayer->PlayerState);
		const bool bMatchesPlayerId = TargetRobotState
			&& !TargetRobotState->GetPlayerAccountId().IsEmpty()
			&& TargetRobotState->GetPlayerAccountId() == TargetPlayerAccountId;
		if (TargetId.IsValid() && bMatchesPlayerId)
		{
			if (TargetPlayer == RequestingPlayer)
			{
				return ERobotWorldKickResult::CannotKickSelf;
			}
			UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
			if (!ServerSubsystem || !ServerSubsystem->IsPlayerReady(TargetId))
			{
				return ERobotWorldKickResult::SaveNotStarted;
			}
			// 先进入 Saving 状态并广播所有存档参与者，再通知目标客户端离开世界。
			if (!ServerSubsystem->QuitGame(TargetId))
			{
				return ERobotWorldKickResult::SaveNotStarted;
			}
			return KickPlayer(TargetPlayer, KickReason.IsEmpty()
				? FText::FromString(TEXT("已被世界房主移出。")) : KickReason)
				? ERobotWorldKickResult::Success : ERobotWorldKickResult::TargetNotFound;
		}
	}
	return ERobotWorldKickResult::TargetNotFound;
}

bool ARobotGameSession::CanKickPlayers(const APlayerController* RequestingPlayer) const
{
	return HasAuthority() && IsKickAuthorized(RequestingPlayer);
}

bool ARobotGameSession::IsKickAuthorized(const APlayerController* RequestingPlayer) const
{
	const UWorldContextSubsystem* WorldContext = GetGameInstance() ? GetGameInstance()->GetSubsystem<UWorldContextSubsystem>() : nullptr;
	if (!IsValid(RequestingPlayer) || !IsValid(RequestingPlayer->PlayerState) || !WorldContext)
	{
		return false;
	}
	const FString& CreatorUserKey = WorldContext->GetCurrentWorld().CreatorUserKey;
	const FString& CreatorPlayerAccountId = WorldContext->GetCurrentWorld().CreatorPlayerAccountId;
	const FUniqueNetIdRepl& RequesterId = RequestingPlayer->PlayerState->GetUniqueId();
	const ARobotPlayerState* RequesterRobotState = Cast<ARobotPlayerState>(RequestingPlayer->PlayerState);
	if (!CreatorPlayerAccountId.IsEmpty() && RequesterRobotState
		&& RequesterRobotState->GetPlayerAccountId() == CreatorPlayerAccountId)
	{
		return true;
	}
	return !CreatorUserKey.IsEmpty() && RequesterId.IsValid()
		&& RobotPlayerIdentity::MatchesStoredKey(CreatorUserKey, RequesterId);
}
