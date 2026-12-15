#include "WorldChatComponent.h"

#include "GameFramework/PlayerController.h"
#include "Robot/Modules/Chat/WorldChatSubsystem.h"

UWorldChatComponent::UWorldChatComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

bool UWorldChatComponent::Req_SendChatMessage(const FString& Content)
{
	return Req_SendChatMessageTracked(Content) > 0;
}

int64 UWorldChatComponent::Req_SendChatMessageTracked(const FString& Content)
{
	const APlayerController* Controller = Cast<APlayerController>(GetOwner());
	if (!Controller || !Controller->IsLocalController())
	{
		FRobotChatSendFeedback Feedback;
		Feedback.Result = ERobotChatSendResult::InvalidLocalController;
		OnChatSendFeedback.Broadcast(Feedback);
		return 0;
	}

	const int64 ClientRequestId = AllocateClientRequestId();
	Req_SendChatMessageOnServer(Content, ClientRequestId);
	return ClientRequestId;
}

void UWorldChatComponent::Req_GetChatHistory()
{
	const APlayerController* Controller = Cast<APlayerController>(GetOwner());
	if (Controller && Controller->IsLocalController())
	{
		Req_GetChatHistoryOnServer();
	}
}

void UWorldChatComponent::Req_SendChatMessageOnServer_Implementation(
	const FString& Content, const int64 ClientRequestId)
{
	FRobotChatSendFeedback Feedback;
	Feedback.ClientRequestId = ClientRequestId;
	if (UWorld* World = GetWorld())
	{
		if (UWorldChatSubsystem* Chat = World->GetSubsystem<UWorldChatSubsystem>())
		{
			FRobotChatMessage Message;
			Feedback.Result = Chat->Server_AddMessage(
				Cast<APlayerController>(GetOwner()), Content, Message, Feedback.RetryAfterSeconds);
			Feedback.MessageId = Message.MessageId;
			Client_ReceiveChatSendFeedback(Feedback);
			return;
		}
	}
	Feedback.Result = ERobotChatSendResult::ServerUnavailable;
	Client_ReceiveChatSendFeedback(Feedback);
}

void UWorldChatComponent::Req_GetChatHistoryOnServer_Implementation()
{
	TArray<FRobotChatMessage> Messages;
	if (UWorld* World = GetWorld())
	{
		if (UWorldChatSubsystem* Chat = World->GetSubsystem<UWorldChatSubsystem>())
		{
			Chat->Server_GetMessages(Messages);
		}
	}
	Client_ReceiveChatHistory(Messages);
}

void UWorldChatComponent::Client_ReceiveChatHistory_Implementation(
	const TArray<FRobotChatMessage>& Messages)
{
	for (const FRobotChatMessage& Message : Messages)
	{
		CacheMessage(Message);
	}
	CachedMessages.Sort([](const FRobotChatMessage& Left, const FRobotChatMessage& Right)
	{
		return Left.Sequence < Right.Sequence;
	});
	OnChatHistoryReceived.Broadcast(CachedMessages);
}

void UWorldChatComponent::Client_ReceiveChatMessage_Implementation(const FRobotChatMessage& Message)
{
	if (CacheMessage(Message))
	{
		OnChatMessageReceived.Broadcast(Message);
	}
}

void UWorldChatComponent::Client_ReceiveChatSendFeedback_Implementation(
	const FRobotChatSendFeedback& Feedback)
{
	OnChatSendFeedback.Broadcast(Feedback);
}

bool UWorldChatComponent::CacheMessage(const FRobotChatMessage& Message)
{
	constexpr int32 MaxCachedChatHistory = 200;
	if (!Message.MessageId.IsValid() || CachedMessageIds.Contains(Message.MessageId))
	{
		return false;
	}
	CachedMessageIds.Add(Message.MessageId);
	CachedMessages.Add(Message);
	if (CachedMessages.Num() > MaxCachedChatHistory)
	{
		int32 OldestIndex = 0;
		for (int32 Index = 1; Index < CachedMessages.Num(); ++Index)
		{
			if (CachedMessages[Index].Sequence < CachedMessages[OldestIndex].Sequence)
			{
				OldestIndex = Index;
			}
		}
		CachedMessageIds.Remove(CachedMessages[OldestIndex].MessageId);
		CachedMessages.RemoveAt(OldestIndex, 1, EAllowShrinking::No);
	}
	return true;
}

int64 UWorldChatComponent::AllocateClientRequestId()
{
	const int64 RequestId = NextClientRequestId++;
	if (NextClientRequestId <= 0)
	{
		NextClientRequestId = 1;
	}
	return RequestId;
}
