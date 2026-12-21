
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "BaseSaveGame.generated.h"
/**
 * 存档规范：
 *
 * 1. 内存对象是唯一工作副本；运行时业务只读写这个对象，不直接访问文件 API。
 * 2. 本地文件是唯一权威持久化；本地原子落盘成功即视为存档成功。
 * 3. 所有落盘必须走 SaveGameSubsystem 的单一入口，使用 revision 和完整对象 Hash，
 *    只写一个 Main 正式槽；登录时只加载一次，运行期只使用内存工作对象。
 * 4. 检测到损坏的本地文件必须提示玩家选择创建新档或返回；SavedAtUnixSeconds
 *    只用于展示和排障，不决定版本胜负。
 * 5. 付费货币、排行榜等联网经济数据不能由离线存档直接决定，必须由服务端校验。
 *
 * 该类只保存元数据和业务字段；脏状态由 SaveGameSubsystem 的写入队列管理。
 */
UCLASS()
class ROBOT_API UBaseSaveGame : public ULocalPlayerSaveGame
{
	GENERATED_BODY()

public:
	/** 第三代存档格式；旧版本必须通过 MigrateFromVersion 才能进入当前流程。 */
	static constexpr int32 CurrentSchemaVersion = 3;
	/** 物品、任务等数据定义版本，结构未变时可独立升级。 */
	static constexpr int32 CurrentContentVersion = 1;

	UPROPERTY()
	int32 SchemaVersion = CurrentSchemaVersion;

	UPROPERTY()
	int32 ContentVersion = CurrentContentVersion;

	UPROPERTY()
	int64 SaveRevision = 0;

	UPROPERTY()
	int64 SavedAtUnixSeconds = 0;

	/** 仅用于排障和冲突提示，不参与版本胜负判定。 */
	UPROPERTY()
	FString LastWriterDeviceId;

	/** 服务器生成的玩家身份；平台身份只用于查找/认证，玩家存档同时保存此绑定。 */
	UPROPERTY()
	FString PlayerAccountId;

	/**
	 * 对完整 UE SaveGameToMemory 字节计算的校验值。
	 * 这不是防作弊签名，只用于发现写坏、截断、错误槽位和平台返回的异常对象。
	 */
	UPROPERTY()
	FString IntegrityHash;

	/** 当前版本可扩展的迁移入口；没有实现迁移时返回 false，加载流程会要求玩家选择创建新档或返回。 */
	virtual bool MigrateFromVersion(int32 OldSchemaVersion)
	{
		return false;
	}

	/** 在完整对象序列化后刷新校验值。 */
	bool RefreshIntegrityHash();
	/** 重新序列化完整对象并校验 IntegrityHash。 */
	bool HasValidIntegrityHash() const;
	FString CalculateIntegrityHash() const;

	virtual bool ValidateSaveData() const
	{
		if (SchemaVersion != CurrentSchemaVersion || ContentVersion != CurrentContentVersion
			|| SaveRevision < 0 || SavedAtUnixSeconds < 0)
		{
			return false;
		}
		if (!PlayerAccountId.IsEmpty())
		{
			FGuid Parsed;
			return FGuid::Parse(PlayerAccountId, Parsed) && Parsed.IsValid();
		}
		return true;
	}
};
