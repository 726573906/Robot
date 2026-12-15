#include "WorldChatSubsystem.h"

#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformTime.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Chat/WorldChatComponent.h"
#include "Robot/Modules/WeatherTime/TimeSubsystem.h"

namespace
{
	constexpr int32 MaxChatLength = 256;
	constexpr int32 MaxChatHistory = 200;
	constexpr double MinChatIntervalSeconds = 1.0;
}

ERobotChatSendResult UWorldChatSubsystem::Server_AddMessage(APlayerController* Sender,
	const FString& RawContent, FRobotChatMessage& OutMessage, float& OutRetryAfterSeconds)
{
	OutMessage = FRobotChatMessage();
	OutRetryAfterSeconds = 0.0f;
	const ARobotPlayerState* RobotState = IsValid(Sender)
		? Cast<ARobotPlayerState>(Sender->PlayerState) : nullptr;
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !IsValid(Sender)
		|| !IsValid(RobotState) || RobotState->GetPlayerAccountId().IsEmpty())
	{
		return ERobotChatSendResult::InvalidSender;
	}

	FString Content = RawContent.TrimStartAndEnd();
	if (Content.IsEmpty())
	{
		return ERobotChatSendResult::EmptyContent;
	}
	if (Content.Len() > MaxChatLength)
	{
		return ERobotChatSendResult::ContentTooLong;
	}
	for (const TCHAR Character : Content)
	{
		if (FChar::IsControl(Character))
		{
			return ERobotChatSendResult::InvalidContent;
		}
	}

	const double Now = FPlatformTime::Seconds();
	for (auto It = LastSendTimes.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	const TWeakObjectPtr<APlayerController> SenderKey(Sender);
	if (const double* LastSendTime = LastSendTimes.Find(SenderKey))
	{
		const double Elapsed = Now - *LastSendTime;
		if (Elapsed < MinChatIntervalSeconds)
		{
			OutRetryAfterSeconds = static_cast<float>(MinChatIntervalSeconds - Elapsed);
			return ERobotChatSendResult::RateLimited;
		}
	}

	FRobotChatMessage& Message = Messages.AddDefaulted_GetRef();
	Message.MessageId = FGuid::NewGuid();
	Message.PlayerAccountId = RobotState->GetPlayerAccountId();
	Message.PlayerName = Sender->PlayerState->GetPlayerName();
	Message.Content = MoveTemp(Content);
	Message.Sequence = NextSequence++;
	if (NextSequence <= 0)
	{
		NextSequence = 1;
	}

	UGameInstance* GameInstance = GetWorld()->GetGameInstance();
	if (const UTimeSubsystem* Time = GameInstance
		? GameInstance->GetSubsystem<UTimeSubsystem>() : nullptr)
	{
		Message.GameTimeSeconds = FMath::Max(0.0, Time->GetTotalTime());
		const FWorldCalendarSnapshot Calendar = Time->GetCalendarSnapshot();
		const float HourOfDay = FMath::Clamp(Time->GetTimeOfDayHours(), 0.0f, 23.99999f);
		const int32 Hour = FMath::FloorToInt(HourOfDay);
		const int32 Minute = FMath::FloorToInt((HourOfDay - Hour) * 60.0f);
		const int32 Second = FMath::Clamp(FMath::FloorToInt((((HourOfDay - Hour) * 60.0f) - Minute) * 60.0f), 0, 59);
		Message.GameTimeText = FString::Printf(TEXT("第 %lld 天 %02d:%02d:%02d"),
			static_cast<long long>(FMath::Max<int64>(1, Calendar.DayNumber)), Hour, Minute, Second);
	}
	else if (const AGameStateBase* GameState = GetWorld()->GetGameState())
	{
		Message.GameTimeSeconds = FMath::Max(0.0, GameState->GetServerWorldTimeSeconds());
		Message.GameTimeText = FString::Printf(TEXT("游戏时间 %.1f 秒"), Message.GameTimeSeconds);
	}
	Message.FormattedMessage = FString::Printf(TEXT("[%s] %s：%s"), *Message.GameTimeText,
		*Message.PlayerName, *Message.Content);
	LastSendTimes.FindOrAdd(SenderKey) = Now;
	OutMessage = Message;
	if (Messages.Num() > MaxChatHistory)
	{
		Messages.RemoveAt(0, Messages.Num() - MaxChatHistory, EAllowShrinking::No);
	}

	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ARobotPlayerController* Controller = Cast<ARobotPlayerController>(*It))
		{
			if (UWorldChatComponent* Chat = Controller->GetWorldChatComponent())
			{
				Chat->Client_ReceiveChatMessage(Message);
			}
		}
	}
	return ERobotChatSendResult::Success;
}

void UWorldChatSubsystem::Server_GetMessages(TArray<FRobotChatMessage>& OutMessages) const
{
	OutMessages = Messages;
}
