
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ItemConfig.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FItemConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText Name;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText Desc;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FSoftObjectPath Icon;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Type;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Sort = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Rare = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 MaxStack = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FSoftClassPath Actor;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Price = -1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Data1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Data2;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Data3;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Data4;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 TotalValue = 0;
	/** 单件道具重量；堆叠数量会按件累计。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float Weight = 0.0f;
};
