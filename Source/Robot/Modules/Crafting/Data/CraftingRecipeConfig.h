#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "CraftingRecipeConfig.generated.h"

/** 配方中的一项道具。Value 用于区分同 ItemId 的不同状态/品质实例。 */
USTRUCT(BlueprintType)
struct FCraftingRecipeItem
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString ItemId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="1"))
	int64 Count = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Value = 0;

	bool IsValid() const
	{
		return !ItemId.IsEmpty() && Count > 0;
	}
};

/**
 * 合成配置表行。RowName 必须与 Id 完全一致；组件只可使用与自身 CraftingGroup 相同的配方。
 * 合成期间 Materials 仅被锁定为完成条件，不会提前扣除；到期时材料和产物在同一次世界存档中提交。
 */
USTRUCT(BlueprintType)
struct FCraftingRecipeConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Id;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName Group;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FCraftingRecipeItem> Materials;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FCraftingRecipeItem Result;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 DurationSeconds = 0;
};
