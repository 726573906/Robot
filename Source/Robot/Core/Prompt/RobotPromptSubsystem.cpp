#include "RobotPromptSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

void URobotPromptSubsystem::ShowPrompt(const FName Code, const FText& Message,
	const ERobotPromptSeverity Severity, const int32 RequestId)
{
	const UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer || Code.IsNone() || Message.IsEmpty())
	{
		return;
	}

	const FString MessageString = Message.ToString();
	const double Now = FPlatformTime::Seconds();
	if (Code == LastPromptCode && MessageString == LastPromptMessage
		&& Severity == LastPromptSeverity && RequestId == LastPromptRequestId
		&& Now - LastPromptTimeSeconds <= 0.25)
	{
		return;
	}
	LastPromptCode = Code;
	LastPromptMessage = MessageString;
	LastPromptSeverity = Severity;
	LastPromptRequestId = RequestId;
	LastPromptTimeSeconds = Now;
	OnPrompt.Broadcast(Code, Message, Severity, RequestId);
}
