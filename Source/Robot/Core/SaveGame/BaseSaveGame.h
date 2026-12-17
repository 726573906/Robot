
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "BaseSaveGame.generated.h"
/**
 * 存档规范（见 C:/Users/x/Desktop/存档.txt）：
 *
 * 1. 内存对象是唯一工作副本；运行时业务只读写这个对象，不直接访问文件或云 API。
 * 2. 本地文件是 offline-first 的权威持久化；本地写成功即视为存档成功，云端只负责
 *    跨设备搬运和异地备份，云失败不能阻塞游戏。
 * 3. 所有落盘必须走 SaveGameSubsystem 的单一入口，使用 revision、checksum 和原子
 *    tmp -> save 替换；旧版本保留为 bak 或隔离副本，禁止静默覆盖冲突。
 * 4. CloudBaseRevision 是上次成功同步到云端的基线。localRevision/base 与云端基线
 *    的比较用于发现双端离线修改；UpdatedAt 只用于展示和辅助排序，不能决定冲突胜负。
 * 5. 付费货币、排行榜等联网经济数据不能由离线存档直接决定，必须由服务端校验。
 *
 * 该类只保存元数据和业务字段；脏状态由 SaveGameSubsystem 的写入队列管理。
 */
UCLASS()
class ROBOT_API UBaseSaveGame : public ULocalPlayerSaveGame
{
	GENERATED_BODY()

public:
	/** 第三代存档格式；不读取或迁移旧版本，旧文件会被隔离后重建。 */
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

	/** 上次确认已上传到云端的本地 revision；本地离线修改不会改变该基线。 */
	UPROPERTY()
	int64 CloudBaseRevision = 0;

	/** 仅用于排障和冲突提示，不参与版本胜负判定。 */
	UPROPERTY()
	FString LastWriterDeviceId;

	/** 服务器生成的玩家身份；平台身份只用于查找/认证，玩家存档同时保存此绑定。 */
	UPROPERTY()
	FString PlayerAccountId;

	virtual bool ValidateSaveData() const
	{
		if (SchemaVersion != CurrentSchemaVersion || ContentVersion != CurrentContentVersion
			|| SaveRevision < 0 || SavedAtUnixSeconds < 0 || CloudBaseRevision < 0
			|| CloudBaseRevision > SaveRevision)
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
