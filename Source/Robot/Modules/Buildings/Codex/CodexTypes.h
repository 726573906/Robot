#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "CodexTypes.generated.h"

/** 图鉴网络快照中的单项属性值；使用数组避免 RPC 直接复制 TMap。 */
USTRUCT(BlueprintType)
struct ROBOT_API FCodexAttributeValueView
{
	GENERATED_BODY()

	/** 属性标识。 */
	UPROPERTY(BlueprintReadOnly)
	FGameplayTag Attribute;
	/** 该道具实例记录的属性值。 */
	UPROPERTY(BlueprintReadOnly)
	float Value = 0.0f;
};

/** 图鉴界面使用的网络安全道具实例快照。 */
USTRUCT(BlueprintType)
struct ROBOT_API FCodexItemView
{
	GENERATED_BODY()

	/** 道具定义 ID。 */
	UPROPERTY(BlueprintReadOnly)
	FString ItemId;
	/** 图鉴中保存的实例数量，当前固定为一件。 */
	UPROPERTY(BlueprintReadOnly)
	int64 Count = 1;
	/** 道具实例整数状态值。 */
	UPROPERTY(BlueprintReadOnly)
	int32 Value = 0;
	/** 道具实例属性；由存档 Map 转换成可安全用于 RPC 的数组。 */
	UPROPERTY(BlueprintReadOnly)
	TArray<FCodexAttributeValueView> AttributeValues;
};

/** 图鉴玩家列表中的轻量玩家摘要。 */
USTRUCT(BlueprintType)
struct ROBOT_API FCodexPlayerSummary
{
	GENERATED_BODY()

	/** 跨平台稳定玩家键，仅用于标识列表条目。 */
	UPROPERTY(BlueprintReadOnly)
	FString UserKey;
	/** 当前角色/玩家显示名称。 */
	UPROPERTY(BlueprintReadOnly)
	FString PlayerName;
	/** 玩家图鉴中的唯一道具条目数量。 */
	UPROPERTY(BlueprintReadOnly)
	int32 EntryCount = 0;
};

/** 有上限的世界玩家图鉴列表页，避免一次可靠 RPC 发送全部玩家数据。 */
USTRUCT(BlueprintType)
struct ROBOT_API FCodexPlayerPage
{
	GENERATED_BODY()

	/** 本页玩家摘要。 */
	UPROPERTY(BlueprintReadOnly)
	TArray<FCodexPlayerSummary> Players;
	/** 下一页起始偏移；没有下一页时等于当前总数。 */
	UPROPERTY(BlueprintReadOnly)
	int32 NextOffset = 0;
	/** 是否仍有后续玩家页。 */
	UPROPERTY(BlueprintReadOnly)
	bool bHasMore = false;
};

/** 单个玩家的有上限图鉴条目页。 */
USTRUCT(BlueprintType)
struct ROBOT_API FCodexEntryPage
{
	GENERATED_BODY()

	/** 服务器是否接受并完成了本次查询。 */
	UPROPERTY(BlueprintReadOnly)
	bool bSucceeded = false;
	/** 被查看玩家的稳定玩家键。 */
	UPROPERTY(BlueprintReadOnly)
	FString UserKey;
	/** 被查看玩家的显示名称。 */
	UPROPERTY(BlueprintReadOnly)
	FString PlayerName;
	/** 本页图鉴道具实例快照。 */
	UPROPERTY(BlueprintReadOnly)
	TArray<FCodexItemView> Entries;
	/** 下一页条目起始偏移。 */
	UPROPERTY(BlueprintReadOnly)
	int32 NextOffset = 0;
	/** 是否仍有后续条目页。 */
	UPROPERTY(BlueprintReadOnly)
	bool bHasMore = false;
};
