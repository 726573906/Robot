#pragma once

#include "CoreMinimal.h"
#include "GameFramework/OnlineReplStructs.h"

/**
 * 平台登录身份的统一比较和键生成方法。
 *
 * FUniqueNetIdRepl::ToString() 只包含平台返回的原始值，不能单独作为跨平台键；
 * 这里把 V1 身份类型（Steam/EOS/RobotLocal 等）一起编码，避免不同身份源串号。
 * 游戏内玩家身份使用 MakeServerPlayerId()，并在角色档案中持久化；两者不可混用。
 */
namespace RobotPlayerIdentity
{
	/** 服务器生成的稳定游戏玩家身份，不能由客户端提交。 */
	ROBOT_API FString MakeServerPlayerId();
	ROBOT_API bool IsValidServerPlayerId(const FString& PlayerId);

	ROBOT_API FString MakeKey(const FUniqueNetIdRepl& UserId);

	ROBOT_API bool Matches(const FUniqueNetIdRepl& Left, const FUniqueNetIdRepl& Right);

	ROBOT_API bool MatchesStoredKey(const FString& StoredKey, const FUniqueNetIdRepl& UserId);
	ROBOT_API bool StoredKeysMatch(const FString& Left, const FString& Right);
}
