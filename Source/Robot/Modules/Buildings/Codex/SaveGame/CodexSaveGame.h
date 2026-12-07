#pragma once

#include "CoreMinimal.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "CodexSaveGame.generated.h"

/** 图鉴和背包之间的可恢复提交/移除事务。 */
USTRUCT()
struct ROBOT_API FCodexTransactionJournal
{
	GENERATED_BODY()

	/** 与背包事务收据共用的唯一 ID。 */
	UPROPERTY()
	FString TransactionId;
	/** 事务所属玩家的认证网络身份。 */
	UPROPERTY()
	FUniqueNetIdRepl UserId;
	/** 事务所属玩家在世界图鉴中的稳定键。 */
	UPROPERTY()
	FString UserKey;
	/** 完整图鉴道具实例。 */
	UPROPERTY()
	FItemData Entry;
	/** 本次背包变更使用的槽位。 */
	UPROPERTY()
	int32 InventorySlot = INDEX_NONE;
	/** true 表示从图鉴移除并返还背包，false 表示从背包提交。 */
	UPROPERTY()
	bool bRemove = false;
};

/** 当前世界中单个玩家的图鉴数据。 */
USTRUCT()
struct ROBOT_API FCodexWorldPlayerData
{
	GENERATED_BODY()

	/** 包含身份来源的稳定玩家键。 */
	UPROPERTY()
	FString UserKey;
	/** 最近一次进入该世界时记录的角色显示名称。 */
	UPROPERTY()
	FString PlayerName;
	/** 道具 ID 到玩家唯一图鉴实例的映射。 */
	UPROPERTY()
	TMap<FString, FItemData> Entries;
	/** 该玩家尚未完成最终提交的跨存档事务。 */
	UPROPERTY()
	TMap<FString, FCodexTransactionJournal> PendingTransactions;
};

/** 当前世界全部玩家的图鉴存档；不同世界由世界命名空间完全隔离。 */
UCLASS()
class ROBOT_API UCodexSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	/** 玩家稳定键到该玩家世界图鉴数据的映射。 */
	UPROPERTY()
	TMap<FString, FCodexWorldPlayerData> Players;

	/** 校验世界玩家、图鉴实例和待恢复跨存档事务。 */
	virtual bool ValidateSaveData() const override;
};
