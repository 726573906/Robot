
#pragma once

#include "CoreMinimal.h"
#include "ItemData.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "UObject/Object.h"
#include "ItemDatas.generated.h"

struct FItemData;
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnItemChanged, int32 /*Slot*/, const FString& /*ItemId*/, int64 /*Count*/);
USTRUCT(BlueprintType)
struct FItemDatas : public FFastArraySerializer
{
	GENERATED_BODY()
	UPROPERTY()
	TArray<FItemData> ItemDatas;
	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FItemData, FItemDatas>(ItemDatas, DeltaParms, *this);
	}

	bool AddCount(const int32 Slot, const FString& ItemId, const int64 Count, const int32 NewValue,
		const TMap<FGameplayTag, float>& NewAttributeValues = TMap<FGameplayTag, float>())
	{
		if (Slot < 0 || ItemId.IsEmpty() || Count == 0 || Count == MIN_int64)
		{
			return false;
		}
		for (const TPair<FGameplayTag, float>& Pair : NewAttributeValues)
		{
			if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
			{
				return false;
			}
		}

		bool bFind = false;
		for (int32 i = 0; i < ItemDatas.Num(); i++)
		{
			auto& OldData = ItemDatas[i];
			if (OldData.Slot == Slot)
			{
				if (!OldData.ItemId.Equals(ItemId, ESearchCase::CaseSensitive)
					|| (Count > 0 && (OldData.Value != NewValue
						|| !OldData.AttributeValues.OrderIndependentCompareEqual(NewAttributeValues)))
					|| OldData.Count < 0
					|| (Count > 0 && OldData.Count > MAX_int64 - Count)
					|| (Count < 0 && OldData.Count < -Count))
				{
					return false;
				}
				OldData.Count += Count;
				bFind = true;
				if (OldData.Count <= 0)
				{
					ItemDatas.RemoveAt(i);
					MarkArrayDirty();
				}
				else
				{
					MarkItemDirty(OldData);
				}
				break;
			}
		}
		if (!bFind && Count > 0)
		{
			FItemData ItemData;
			ItemData.Slot = Slot;
			ItemData.ItemId = ItemId;
			ItemData.Count = Count;
			ItemData.Value = NewValue;
			ItemData.AttributeValues = NewAttributeValues;
			ItemDatas.Add(ItemData);
			MarkItemDirty(ItemDatas.Last());
		}
		return bFind || Count > 0;
	}

	int64 GetCount(const FString& ItemId) const
	{
		int64 TotalCount = 0;
		for (const auto& ItemData : ItemDatas)
		{
			if (ItemData.ItemId.Equals(ItemId, ESearchCase::CaseSensitive) && ItemData.Count > 0)
			{
				if (ItemData.Count > MAX_int64 - TotalCount)
				{
					return MAX_int64;
				}
				TotalCount += ItemData.Count;
			}
		}
		return TotalCount;
	}

	void Clear()
	{
		ItemDatas.Empty();
		MarkArrayDirty();
	}

	void InitItems(const TArray<FItemData>& InItemDatas)
	{
		ItemDatas = InItemDatas;
		MarkArrayDirty();
	}
};

template <>
struct TStructOpsTypeTraits<FItemDatas> : public TStructOpsTypeTraitsBase2<FItemDatas>
{
	enum { WithNetDeltaSerializer = true };
};
