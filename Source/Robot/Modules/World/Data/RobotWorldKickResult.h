#pragma once

#include "CoreMinimal.h"
#include "RobotWorldKickResult.generated.h"

/** 世界创建者踢人请求的服务器权威结果。 */
UENUM(BlueprintType)
enum class ERobotWorldKickResult : uint8
{
	/** 目标存档流程已经启动，并已通知客户端离开。 */
	Success,
	/** 请求玩家不是当前世界的持久化创建者。 */
	NotAuthorized,
	/** 目标账号键为空、过长或格式不可用。 */
	InvalidTarget,
	/** 请求玩家尝试踢出自己。 */
	CannotKickSelf,
	/** 当前世界中没有找到对应在线玩家。 */
	TargetNotFound,
	/** 目标玩家尚未 Ready，或退出存档屏障未能启动。 */
	SaveNotStarted
};
