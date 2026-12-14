#pragma once

#include "CoreMinimal.h"
#include "RobotChatTypes.generated.h"

UENUM(BlueprintType)
enum class ERobotChatSendResult : uint8
{
	Success,
	InvalidLocalController,
	ServerUnavailable,
	InvalidSender,
	EmptyContent,
	ContentTooLong,
	InvalidContent,
	RateLimited
};

/** 一次聊天发送请求的服务器结果。 */
USTRUCT(BlueprintType)
struct FRobotChatSendFeedback
{
	GENERATED_BODY()

	/** 客户端请求序号，用于界面匹配待发送消息。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	int64 ClientRequestId = 0;

	UPROPERTY(BlueprintReadOnly, Category="Chat")
	ERobotChatSendResult Result = ERobotChatSendResult::ServerUnavailable;

	/** 触发频率限制时，距离允许再次发送的秒数。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	float RetryAfterSeconds = 0.0f;

	/** 发送成功后对应的服务器消息 ID。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	FGuid MessageId;
};

/** 一条世界聊天记录。记录只存在于当前世界服务器内存中，不参与任何存档。 */
USTRUCT(BlueprintType)
struct FRobotChatMessage
{
	GENERATED_BODY()

	/** 服务器生成的稳定消息 ID，用于历史和实时消息合并去重。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	FGuid MessageId;

	UPROPERTY(BlueprintReadOnly, Category="Chat")
	FString PlayerAccountId;

	UPROPERTY(BlueprintReadOnly, Category="Chat")
	FString PlayerName;

	UPROPERTY(BlueprintReadOnly, Category="Chat")
	FString Content;

	/** 世界游戏时间（秒），由服务器权威世界时间生成。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	double GameTimeSeconds = 0.0;

	/** 面向 UI 的游戏内时间，例如“第 3 天 14:05:09”。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	FString GameTimeText;

	/** 已组合好的显示文本，格式为“[游戏时间] 玩家名：内容”。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	FString FormattedMessage;

	/** 服务器内存序号，便于界面增量排序。 */
	UPROPERTY(BlueprintReadOnly, Category="Chat")
	int64 Sequence = 0;
};
