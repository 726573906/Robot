#pragma once

#include "CoreMinimal.h"
#include "CommonSessionSubsystem.h"
#include "RobotWorldInfo.generated.h"

/** 服务世界注册信息；WorldId 同时作为各世界独立存档的命名空间。 */
USTRUCT(BlueprintType)
struct FRobotWorldInfo
{
	GENERATED_BODY()

	/** 创建世界时生成且永不复用的稳定 ID。 */
	UPROPERTY(BlueprintReadOnly, Category="World")
	FString WorldId;

	/** 世界与其绑定在线会话共用的唯一显示名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="World")
	FString WorldName;

	/** 首次创建该世界的玩家稳定账号键，也是唯一拥有踢人权限的房主。 */
	UPROPERTY(BlueprintReadOnly, Category="World")
	FString CreatorUserKey;

	/** 服务器生成的房主玩家身份；与 CreatorUserKey（平台身份）绑定。 */
	UPROPERTY(BlueprintReadOnly, Category="World")
	FString CreatorPlayerAccountId;

	/** 世界使用的地图主资产。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="World")
	FPrimaryAssetId MapId;

	/** 世界允许的玩家人数上限。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="World", meta=(ClampMin="1", ClampMax="128"))
	int32 MaxPlayerCount = 4;

	/** 当前在线会话剩余可加入人数；此字段不写入权威注册配置。 */
	UPROPERTY(Transient, BlueprintReadOnly, Category="World")
	int32 OpenPlayerCount = 0;

	/** 当前列表项是否具有可加入的在线会话。 */
	UPROPERTY(Transient, BlueprintReadOnly, Category="World")
	bool bOnline = false;

	/** 世界是否允许通过服务器列表公开发现。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="World")
	bool bPublic = true;

	/** 在线会话使用的网络模式。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="World")
	ECommonSessionOnlineMode OnlineMode = ECommonSessionOnlineMode::Online;

	/** 在线会话是否使用平台 Lobby。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="World")
	bool bUseLobbies = true;

	/** 世界首次创建成功时的 UTC Unix 秒。 */
	UPROPERTY(BlueprintReadOnly, Category="World")
	int64 CreatedAtUnixSeconds = 0;
};
