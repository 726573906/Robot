
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ShopConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FShopConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Key;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString NpcId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString ItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Limit = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Money;
	/** 为 true 时使用玩家绑定的数值货币；false 时使用 Money 指定的货币道具。Money 为空也兼容为数值货币。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	bool bUseNumericCurrency = false;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Count = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	bool bRefresh = false;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Order = 0;

	bool UsesNumericCurrency() const
	{
		return bUseNumericCurrency || Money.IsEmpty();
	}
};
