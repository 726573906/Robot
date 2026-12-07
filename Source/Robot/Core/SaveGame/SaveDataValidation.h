
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

namespace RobotSaveDataValidation
{
	template <typename TItemData>
	bool AreItemEntriesValid(const TArray<TItemData>& Items)
	{
		TSet<int32> UsedSlots;
		for (const TItemData& Item : Items)
		{
			if (Item.Slot < 0 || Item.ItemId.IsEmpty() || Item.Count <= 0 || UsedSlots.Contains(Item.Slot))
			{
				return false;
			}
			for (const TPair<FGameplayTag, float>& Pair : Item.AttributeValues)
			{
				if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
				{
					return false;
				}
			}
			UsedSlots.Add(Item.Slot);
		}
		return true;
	}

	inline bool IsTransformValid(const FTransform& Transform)
	{
		return !Transform.ContainsNaN();
	}
}
