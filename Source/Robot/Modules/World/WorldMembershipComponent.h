#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Robot/Modules/World/Data/RobotWorldKickResult.h"
#include "Robot/Modules/World/Data/RobotWorldPlayerInfo.h"
#include "WorldMembershipComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotWorldPlayersReceived,
	const TArray<FRobotWorldPlayerInfo>&, Players);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotWorldKickFinished, ERobotWorldKickResult, Result, const FString&, TargetPlayerAccountId, const FText&, Message);

/** PlayerController 持有的世界成员通讯组件，只负责玩家列表和房主踢人 RPC。 */
UCLASS(ClassGroup=(Robot), meta=(BlueprintSpawnableComponent))
class ROBOT_API UWorldMembershipComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** 创建无 Tick、默认复制的世界成员通讯组件。 */
	UWorldMembershipComponent();

	/** 从当前世界服务器拉取权威在线角色列表。 */
	UFUNCTION(BlueprintCallable, Category="World|Players")
	void Req_GetWorldPlayers();

	/** 请求踢出指定账号；结果通过 OnWorldKickFinished 返回。 */
	UFUNCTION(BlueprintCallable, Category="World|Players")
	void Req_KickWorldPlayer(const FString& TargetPlayerAccountId, const FText& Reason);

	/** 权威世界玩家列表返回事件。 */
	UPROPERTY(BlueprintAssignable, Category="World|Players")
	FOnRobotWorldPlayersReceived OnWorldPlayersReceived;

	/** 踢人请求完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="World|Players")
	FOnRobotWorldKickFinished OnWorldKickFinished;

private:
	/** 服务器枚举生命周期为 Ready 的 PlayerState 并生成权威列表。 */
	UFUNCTION(Server, Reliable)
	void Req_GetWorldPlayersOnServer();
	/** 客户端接收服务器生成的世界成员列表。 */
	UFUNCTION(Client, Reliable)
	void Client_ReceiveWorldPlayers(const TArray<FRobotWorldPlayerInfo>& Players);
	/** 服务器复核踢人权限、目标身份并启动目标存档流程。 */
	UFUNCTION(Server, Reliable)
	void Req_KickWorldPlayerOnServer(const FString& TargetPlayerAccountId, const FText& Reason);
	/** 客户端接收踢人操作的明确结果与提示文本。 */
	UFUNCTION(Client, Reliable)
	void Client_WorldKickFinished(ERobotWorldKickResult Result, const FString& TargetPlayerAccountId, const FText& Message);
};
