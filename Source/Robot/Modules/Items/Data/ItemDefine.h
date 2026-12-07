
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Robot/Modules/Items/Cfgs/ItemConfig.h"
#include "Robot/Modules/Items/Cfgs/ItemTypeConfig.h"
#include "Robot/Modules/Items/Cfgs/RareConfig.h"
#include "UObject/Object.h"
#include "ItemDefine.generated.h"

/**
 * 
 */
UCLASS(Blueprintable)
class ROBOT_API UItemDefine : public UObject
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FItemConfig ItemConfig;
	UPROPERTY(Transient)
	FItemTypeConfig ItemTypeConfig;
	UPROPERTY(Transient)
	FRareConfig RareConfig;
	UPROPERTY(Transient)
	int64 CreateTime = 0;
	UPROPERTY(Transient)
	int64 Count = 0;
	UPROPERTY(Transient)
	int32 Value = 0;
	UPROPERTY(Transient)
	TMap<FGameplayTag, float> AttributeValues;

public:
	void Init(const FItemConfig& InItemConfig, const FItemTypeConfig& InItemTypeConfig, const FRareConfig& InRareConfig)
	{
		ItemConfig = InItemConfig;
		ItemTypeConfig = InItemTypeConfig;
		RareConfig = InRareConfig;
	}

	void SetTime(const int64 Time)
	{
		CreateTime = Time;
	}

	void SetCount(const int64 NewCount)
	{
		if (NewCount >= 0)
		{
			Count = NewCount;
		}
	}

	void AddCount(const int64 NewCount)
	{
		Count += NewCount;
		if (Count <= 0)
		{
			Count = 0;
		}
	}

	void SetValue(const int32 NewValue)
	{
		Value = NewValue;
	}

	void SetAttributeValues(const TMap<FGameplayTag, float>& NewAttributeValues)
	{
		AttributeValues.Reset();
		for (const TPair<FGameplayTag, float>& Pair : NewAttributeValues)
		{
			if (Pair.Key.IsValid() && FMath::IsFinite(Pair.Value))
			{
				AttributeValues.Add(Pair.Key, FMath::Max(0.0f, Pair.Value));
			}
		}
	}

	/** 查询或计算 GetValue。 */
	UFUNCTION(BlueprintPure)
	int32 GetValue() const
	{
		return Value;
	}

	/** 返回机械核心等有状态物品的逐属性当前值副本。 */
	UFUNCTION(BlueprintPure)
	TMap<FGameplayTag, float> GetAttributeValues() const
	{
		return AttributeValues;
	}

	/** 查询或计算 GetCount。 */
	UFUNCTION(BlueprintPure)
	int64 GetCount() const
	{
		return Count;
	}

	/** 查询或计算 GetCreateTime。 */
	UFUNCTION(BlueprintPure)
	int64 GetCreateTime() const
	{
		return CreateTime;
	}

	/** 查询或计算 GetPrice。 */
	UFUNCTION(BlueprintPure)
	int32 GetPrice() const
	{
		return ItemConfig.Price;
	}

	/** 查询或计算 GetItemId。 */
	UFUNCTION(BlueprintPure)
	FString GetItemId() const
	{
		return ItemConfig.Id;
	}

	/** 查询或计算 GetItemName。 */
	UFUNCTION(BlueprintPure)
	FText GetItemName() const
	{
		return ItemConfig.Name;
	}

	/** 查询或计算 GetItemDesc。 */
	UFUNCTION(BlueprintPure)
	FText GetItemDesc() const
	{
		return ItemConfig.Desc;
	}

	/** 查询或计算 GetItemIcon。 */
	UFUNCTION(BlueprintPure)
	FSoftObjectPath GetItemIcon() const
	{
		return ItemConfig.Icon;
	}

	/** 查询或计算 GetItemSort。 */
	UFUNCTION(BlueprintPure)
	int32 GetItemSort() const
	{
		return ItemConfig.Sort;
	}

	/** 查询或计算 GetItemMaxStack。 */
	UFUNCTION(BlueprintPure)
	int32 GetItemMaxStack() const
	{
		return ItemConfig.MaxStack;
	}

	UFUNCTION(BlueprintPure)
	float GetItemWeight() const
	{
		return FMath::IsFinite(ItemConfig.Weight) ? FMath::Max(0.0f, ItemConfig.Weight) : 0.0f;
	}

	/** 查询或计算 GetItemActor。 */
	UFUNCTION(BlueprintPure)
	FSoftClassPath GetItemActor() const
	{
		return ItemConfig.Actor;
	}

	/** 查询或计算 GetRareIcon。 */
	UFUNCTION(BlueprintPure)
	FSoftObjectPath GetRareIcon()
	{
		return RareConfig.Icon;
	}

	/** 查询或计算 GetItemTypeName。 */
	UFUNCTION(BlueprintPure)
	FText GetItemTypeName() const
	{
		return ItemTypeConfig.Name;
	}

	/** 查询或计算 GetItemTypePage。 */
	UFUNCTION(BlueprintPure)
	int32 GetItemTypePage() const
	{
		return ItemTypeConfig.Page;
	}
};
