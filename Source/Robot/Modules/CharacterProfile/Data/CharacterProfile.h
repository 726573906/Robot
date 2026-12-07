#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "CharacterProfile.generated.h"

/** 账号唯一角色的持久档案；角色一旦创建便不能通过创建接口覆盖。 */
USTRUCT(BlueprintType)
struct FRobotCharacterProfile
{
	GENERATED_BODY()

	/** 平台身份绑定键，由服务器复核；不是游戏内玩家编号。 */
	UPROPERTY(BlueprintReadOnly, Category="Character Profile")
	FString OwnerId;

	/** 服务器在创号时生成的稳定游戏玩家身份；客户端不得指定或覆盖。 */
	UPROPERTY(BlueprintReadOnly, Category="Character Profile")
	FString PlayerAccountId;

	/** 玩家在创建角色时设置并永久保存的显示名称。 */
	UPROPERTY(BlueprintReadOnly, Category="Character Profile")
	FText CharacterName;

	/** 角色首次创建成功时的 UTC Unix 秒。 */
	UPROPERTY(BlueprintReadOnly, Category="Character Profile")
	int64 CreatedAtUnixSeconds = 0;

	/** 三个必要字段均有效时才视为已经完成不可重复的角色创建。 */
	bool IsCreated() const
	{
		return !OwnerId.IsEmpty() && !CharacterName.IsEmpty() && CreatedAtUnixSeconds > 0;
	}

	bool HasServerPlayerId() const
	{
		return RobotPlayerIdentity::IsValidServerPlayerId(PlayerAccountId);
	}
};
