#include "WorldMembershipComponent.h"

#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Robot/Core/GameMode/RobotGameMode.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"

UWorldMembershipComponent::UWorldMembershipComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UWorldMembershipComponent::Req_GetWorldPlayers()
{
	const APlayerController* Controller = Cast<APlayerController>(GetOwner());
	if (Controller && Controller->IsLocalController())
	{
		Req_GetWorldPlayersOnServer();
	}
}

void UWorldMembershipComponent::Req_GetWorldPlayersOnServer_Implementation()
{
	TArray<FRobotWorldPlayerInfo> Players;
	const APlayerController* Requester = Cast<APlayerController>(GetOwner());
	const AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	const ARobotGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<ARobotGameMode>() : nullptr;
	const UServerSubsystem* Server = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	const bool bCanKickPlayers = GameMode && GameMode->CanKickPlayers(Requester);
	if (GameState)
	{
		// 只暴露完成全部存档加载的玩家，Loading/Saving 玩家不进入可操作成员列表。
		for (const APlayerState* Candidate : GameState->PlayerArray)
		{
			if (!Candidate || !Candidate->GetUniqueId().IsValid()
				|| !Server || !Server->IsPlayerReady(Candidate->GetUniqueId())) continue;
			FRobotWorldPlayerInfo& Info = Players.AddDefaulted_GetRef();
			const ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(Candidate);
			Info.PlayerAccountId = RobotState ? RobotState->GetPlayerAccountId() : FString();
			// 兼容旧客户端；新客户端只应使用 PlayerAccountId。
			Info.UserId = Info.PlayerAccountId.IsEmpty()
				? RobotPlayerIdentity::MakeKey(Candidate->GetUniqueId()) : Info.PlayerAccountId;
			Info.CharacterName = FText::FromString(Candidate->GetPlayerName());
			Info.bIsRequester = Requester && Candidate == Requester->PlayerState;
			Info.bCanKick = bCanKickPlayers && !Info.bIsRequester;
		}
	}
	Players.Sort([](const FRobotWorldPlayerInfo& Left, const FRobotWorldPlayerInfo& Right)
	{
		return Left.CharacterName.ToString() < Right.CharacterName.ToString();
	});
	Client_ReceiveWorldPlayers(Players);
}

void UWorldMembershipComponent::Client_ReceiveWorldPlayers_Implementation(const TArray<FRobotWorldPlayerInfo>& Players)
{
	OnWorldPlayersReceived.Broadcast(Players);
}

void UWorldMembershipComponent::Req_KickWorldPlayer(const FString& TargetPlayerAccountId, const FText& Reason)
{
	const APlayerController* Controller = Cast<APlayerController>(GetOwner());
	if (!Controller || !Controller->IsLocalController() || !RobotPlayerIdentity::IsValidServerPlayerId(TargetPlayerAccountId))
	{
		const FText Message = FText::FromString(TEXT("目标玩家无效。"));
		OnWorldKickFinished.Broadcast(ERobotWorldKickResult::InvalidTarget, TargetPlayerAccountId, Message);
		if (ARobotPlayerController* RobotController = Cast<ARobotPlayerController>(GetOwner()))
		{
			RobotController->NotifyClientPrompt(TEXT("World.KickInvalidTarget"), Message,
				ERobotPromptSeverity::Warning);
		}
		return;
	}
	Req_KickWorldPlayerOnServer(TargetPlayerAccountId, Reason);
}

void UWorldMembershipComponent::Req_KickWorldPlayerOnServer_Implementation(const FString& TargetPlayerAccountId, const FText& Reason)
{
	if (!RobotPlayerIdentity::IsValidServerPlayerId(TargetPlayerAccountId))
	{
		Client_WorldKickFinished(ERobotWorldKickResult::InvalidTarget, TargetPlayerAccountId,
			FText::FromString(TEXT("目标玩家标识无效。")));
		return;
	}
	// 原因文本由服务器截断，避免客户端提交超长网络数据进入系统消息。
	const FText SafeReason = FText::FromString(Reason.ToString().TrimStartAndEnd().Left(128));
	ERobotWorldKickResult Result = ERobotWorldKickResult::TargetNotFound;
	if (ARobotGameMode* GameMode = GetWorld()->GetAuthGameMode<ARobotGameMode>())
	{
		Result = GameMode->KickPlayerByPlayerAccountId(
			Cast<APlayerController>(GetOwner()), TargetPlayerAccountId, SafeReason);
	}
	FText Message;
	switch (Result)
	{
	case ERobotWorldKickResult::Success: Message = FText::FromString(TEXT("玩家已移出世界。")); break;
	case ERobotWorldKickResult::NotAuthorized: Message = FText::FromString(TEXT("只有世界创建者可以踢出玩家。")); break;
	case ERobotWorldKickResult::CannotKickSelf: Message = FText::FromString(TEXT("不能踢出自己。")); break;
	case ERobotWorldKickResult::SaveNotStarted: Message = FText::FromString(TEXT("目标玩家数据保存未能启动。")); break;
	default: Message = FText::FromString(TEXT("目标玩家不存在或已经离开。")); break;
	}
	Client_WorldKickFinished(Result, TargetPlayerAccountId, Message);
	if (Result == ERobotWorldKickResult::Success)
	{
		Req_GetWorldPlayersOnServer();
	}
}

void UWorldMembershipComponent::Client_WorldKickFinished_Implementation(const ERobotWorldKickResult Result, const FString& TargetPlayerAccountId, const FText& Message)
{
	OnWorldKickFinished.Broadcast(Result, TargetPlayerAccountId, Message);
	if (ARobotPlayerController* Controller = Cast<ARobotPlayerController>(GetOwner()))
	{
		Controller->NotifyClientPrompt(
			Result == ERobotWorldKickResult::Success ? FName(TEXT("World.KickSucceeded")) : FName(TEXT("World.KickFailed")),
			Message,
			Result == ERobotWorldKickResult::Success ? ERobotPromptSeverity::Success : ERobotPromptSeverity::Error);
	}
}
