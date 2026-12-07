#pragma once

#include "CoreMinimal.h"
#include "RobotWorldPlayerInfo.generated.h"

/** 世界内权威在线玩家列表项。 */
USTRUCT(BlueprintType)
struct FRobotWorldPlayerInfo
{
	GENERATED_BODY()

	/** 包含身份来源的稳定账号键，用于服务器踢人请求。 */
	UPROPERTY(BlueprintReadOnly, Category="World Player")
	FString UserId;

	/** 服务器生成的稳定玩家身份；新接口使用此字段，UserId 仅兼容旧 UI。 */
	UPROPERTY(BlueprintReadOnly, Category="World Player")
	FString PlayerAccountId;

	/** 从角色档案存档恢复的角色名称。 */
	UPROPERTY(BlueprintReadOnly, Category="World Player")
	FText CharacterName;

	/** 该列表项是否是当前请求玩家。 */
	UPROPERTY(BlueprintReadOnly, Category="World Player")
	bool bIsRequester = false;

	/** 当前请求玩家是否是世界创建者且有权踢出该列表项。 */
	UPROPERTY(BlueprintReadOnly, Category="World Player")
	bool bCanKick = false;
};
