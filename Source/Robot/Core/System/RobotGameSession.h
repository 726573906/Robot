
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameSession.h"
#include "Robot/Modules/World/Data/RobotWorldKickResult.h"
#include "RobotGameSession.generated.h"

UCLASS(Config = Game)
class ROBOT_API ARobotGameSession : public AGameSession
{
	GENERATED_BODY()

public:
	/** 创建不需要 Tick 的权威世界会话管理器。 */
	ARobotGameSession();

	/** 校验请求权限和目标身份，先启动存档再把目标移出世界。 */
	ERobotWorldKickResult KickPlayerByPlayerAccountId(APlayerController* RequestingPlayer, const FString& TargetPlayerAccountId, const FText& KickReason);
	/** 返回请求者是否是当前世界注册信息中持久化的唯一创建者。 */
	bool CanKickPlayers(const APlayerController* RequestingPlayer) const;

private:
	/** 只在服务器上比较请求者与当前世界创建者的稳定账号键。 */
	bool IsKickAuthorized(const APlayerController* RequestingPlayer) const;
};
