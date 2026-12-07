#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "GarbagePileConfig.generated.h"

USTRUCT(BlueprintType)
struct ROBOT_API FGarbagePileItem : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString ItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1"))
	int64 Count = 1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Value = 0;

	bool IsValid() const { return !ItemId.IsEmpty() && Count > 0; }
};

/** 公共垃圾堆配置；Id 必须与 DataTable 行名一致。 */
USTRUCT(BlueprintType)
struct ROBOT_API FGarbagePileConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	/** 垃圾堆为空后首次交互时生成的普通物品。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TArray<FGarbagePileItem> Items;
	/** 空仓交互时间到下一次允许刷新之间的秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 RefreshIntervalSeconds = 300;
	/** 彩蛋道具 ID；空值表示该垃圾堆没有彩蛋。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString EasterEggItemId;
	/** 彩蛋道具放入后到下次打开触发之间的秒数。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 EasterEggTriggerIntervalSeconds = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TArray<FGarbagePileItem> EasterEggRewards;
	/** 该垃圾堆最多可触发彩蛋的次数；次数绑定垃圾堆，不绑定玩家。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 EasterEggTriggerCount = 0;

	bool IsValid(FString* OutError = nullptr) const;
};
