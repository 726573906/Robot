#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Robot/Modules/Chat/RobotChatTypes.h"
#include "WorldChatComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotChatMessageReceived,
	const FRobotChatMessage&, Message);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotChatHistoryReceived,
	const TArray<FRobotChatMessage>&, Messages);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotChatSendFeedback,
	const FRobotChatSendFeedback&, Feedback);

/** PlayerController 持有的世界聊天通讯组件，负责发送、拉取和接收聊天记录。 */
UCLASS(ClassGroup=(Robot), meta=(BlueprintSpawnableComponent))
class ROBOT_API UWorldChatComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UWorldChatComponent();

	/** 向世界所有玩家广播一条消息。服务器最终结果通过 OnChatSendFeedback 返回。 */
	UFUNCTION(BlueprintCallable, Category="Chat")
	bool Req_SendChatMessage(const FString& Content);
	/** 发送并返回客户端请求序号；返回 0 表示本地没有有效的发送控制器。 */
	UFUNCTION(BlueprintCallable, Category="Chat")
	int64 Req_SendChatMessageTracked(const FString& Content);
	/** 拉取当前世界服务器内存中的全部聊天记录。 */
	UFUNCTION(BlueprintCallable, Category="Chat")
	void Req_GetChatHistory();
	/** 当前客户端缓存的聊天记录；不会写入存档。 */
	UFUNCTION(BlueprintPure, Category="Chat")
	const TArray<FRobotChatMessage>& GetCachedMessages() const { return CachedMessages; }

	UPROPERTY(BlueprintAssignable, Category="Chat")
	FOnRobotChatMessageReceived OnChatMessageReceived;
	UPROPERTY(BlueprintAssignable, Category="Chat")
	FOnRobotChatHistoryReceived OnChatHistoryReceived;
	/** 每次发送请求都会收到结果；失败时 Result 和 RetryAfterSeconds 可直接用于界面反馈。 */
	UPROPERTY(BlueprintAssignable, Category="Chat")
	FOnRobotChatSendFeedback OnChatSendFeedback;

	/** 服务器广播新消息时调用；只应由服务器调用。 */
	UFUNCTION(Client, Reliable)
	void Client_ReceiveChatMessage(const FRobotChatMessage& Message);

private:
	UFUNCTION(Server, Reliable)
	void Req_SendChatMessageOnServer(const FString& Content, int64 ClientRequestId);
	UFUNCTION(Server, Reliable)
	void Req_GetChatHistoryOnServer();
	UFUNCTION(Client, Reliable)
	void Client_ReceiveChatHistory(const TArray<FRobotChatMessage>& Messages);
	UFUNCTION(Client, Reliable)
	void Client_ReceiveChatSendFeedback(const FRobotChatSendFeedback& Feedback);

	bool CacheMessage(const FRobotChatMessage& Message);
	int64 AllocateClientRequestId();

	UPROPERTY(Transient)
	TArray<FRobotChatMessage> CachedMessages;
	TSet<FGuid> CachedMessageIds;
	int64 NextClientRequestId = 1;
};
