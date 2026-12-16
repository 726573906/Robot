#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Robot/Modules/Chat/RobotChatTypes.h"
#include "WorldChatSubsystem.generated.h"

class APlayerController;

/** 当前世界的临时聊天记录。服务器保存，世界销毁时自动清空。 */
UCLASS()
class ROBOT_API UWorldChatSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** 服务器校验并追加一条聊天，然后广播给当前世界所有玩家。 */
	ERobotChatSendResult Server_AddMessage(APlayerController* Sender, const FString& RawContent,
		FRobotChatMessage& OutMessage, float& OutRetryAfterSeconds);
	/** 服务器返回当前世界全部聊天记录。 */
	void Server_GetMessages(TArray<FRobotChatMessage>& OutMessages) const;

private:
	TArray<FRobotChatMessage> Messages;
	/** 以稳定玩家身份为键，避免重新登录后换 Controller 实例绕过限流。 */
	TMap<FString, double> LastSendTimes;
	int64 NextSequence = 1;
};
