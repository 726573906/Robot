
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "UObject/Object.h"
#include "ItemData.generated.h"

struct FItemDatas;
/** 背包、储物箱和死亡箱共用的单个物品实例数据。 */
USTRUCT(BlueprintType)
struct FItemData : public FFastArraySerializerItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite)
	int32 Slot = 0;
	UPROPERTY(BlueprintReadWrite)
	FString ItemId;
	UPROPERTY(BlueprintReadWrite)
	int64 Count = 0;
	UPROPERTY(BlueprintReadWrite)
	int32 Value = 0;
	UPROPERTY(BlueprintReadWrite, meta=(Categories="XAttrKey", ClampMin="0.0"))
	TMap<FGameplayTag, float> AttributeValues;
};
