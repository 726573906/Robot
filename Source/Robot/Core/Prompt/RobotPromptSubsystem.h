#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RobotPromptSubsystem.generated.h"

UENUM(BlueprintType)
enum class ERobotPromptSeverity : uint8
{
	Info,
	Success,
	Warning,
	Error
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FOnRobotPrompt,
	FName, Code,
	const FText&, Message,
	ERobotPromptSeverity, Severity,
	int32, RequestId);

/**
 * 客户端所有用户提示的唯一派发点。业务代码只提交稳定错误码和文本，具体展示由客户端监听者决定。
 */
UCLASS()
class ROBOT_API URobotPromptSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintAssignable, Category="Robot|Prompt")
	FOnRobotPrompt OnPrompt;

	/** 在本地客户端派发提示；Dedicated Server 上调用会被忽略。 */
	UFUNCTION(BlueprintCallable, Category="Robot|Prompt")
	void ShowPrompt(FName Code, const FText& Message,
		ERobotPromptSeverity Severity = ERobotPromptSeverity::Error, int32 RequestId = -1);

private:
	FName LastPromptCode;
	FString LastPromptMessage;
	ERobotPromptSeverity LastPromptSeverity = ERobotPromptSeverity::Info;
	int32 LastPromptRequestId = INDEX_NONE;
	double LastPromptTimeSeconds = -DBL_MAX;
};
