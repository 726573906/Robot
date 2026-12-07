#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "RandomEventBoxConfig.generated.h"

/** 随机事件掉落物中的一项奖励；掉落物通过共享宝箱流程领取。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRandomEventBoxReward : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString ItemId;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1"))
	int64 Count = 1;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Value = 0;

	bool IsValid() const;
};

/** 一个随机事件盒子的服务器权威配置；Id 必须与 DataTable 行名一致。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRandomEventBoxConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;

	/** 掉落物交互时写入其宝箱的奖励列表。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TArray<FRandomEventBoxReward> Rewards;

	/** 掉落物砸中玩家时使用的伤害类型。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(Categories="DamageType"))
	FGameplayTag DamageType;

	/** 掉落物砸中玩家时使用的单次伤害值。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float DamageValue = 10.0f;

	/** 玩家进入盒子时独立执行一次的掉落概率，范围 0-1。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0", ClampMax="1.0"))
	float TriggerProbability = 1.0f;

	/** 盒子触发范围半径的一半；三个轴分别控制进入范围。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1.0"))
	FVector TriggerExtent = FVector(100.0f, 100.0f, 100.0f);

	/** 掉落物生成在盒子上方的高度（厘米）。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float DropHeight = 300.0f;

	/** 掉落物砸中玩家时的水平击退速度。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float KnockbackHorizontal = 500.0f;

	/** 掉落物砸中玩家时的垂直击退速度。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float KnockbackVertical = 250.0f;

	bool IsValid(FString* OutError = nullptr) const;
};
