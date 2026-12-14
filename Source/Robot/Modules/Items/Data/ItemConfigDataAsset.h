
#pragma once

#include "CoreMinimal.h"
#include "ItemDefine.h"
#include "ItemWeightData.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "Robot/Modules/Items/Cfgs/ItemConfig.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "ItemConfigDataAsset.generated.h"

class UItemDefine;
/**
 * 
 */
UCLASS()
class ROBOT_API UItemConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.ItemConfig"))
	TObjectPtr<UDataTable> Item;
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.ItemTypeConfig"))
	TObjectPtr<UDataTable> ItemType;
	UPROPERTY(EditDefaultsOnly, meta=(RequiredAssetDataTags = "RowStructure=/Script/Robot.RareConfig"))
	TObjectPtr<UDataTable> Rare;
	UPROPERTY(EditDefaultsOnly)
	TMap<FString, TSubclassOf<UItemDefine>> ItemDefineMap;

public:
	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetItemConfigDataAssetName());
	}

	static FName GetItemConfigDataAssetName()
	{
		return FName("RobotItemConfigDataAsset");
	}

	FString GetItemTypeByItemId(const FString& ItemId) const
	{
		if (FItemConfig ItemConfig; GetItemConfigByItemId(ItemId, ItemConfig))
		{
			return ItemConfig.Type;
		}
		return "";
	}

	TSubclassOf<UItemDefine> GetItemDefineByType(const FString& Type) const
	{
		if (const auto ItemDefine = ItemDefineMap.Find(Type))
		{
			return *ItemDefine;
		}
		return UItemDefine::StaticClass();
	}

	bool GetItemConfigByItemId(const FString& ItemId, FItemConfig& ItemConfig) const
	{
		if (!Item)
		{
			UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset: Item data table is null"));
			return false;
		}
		if (const auto Cfg = Item->FindRow<FItemConfig>(FName(ItemId), "GetItemConfigByItemId"))
		{
			if (!FMath::IsFinite(Cfg->Weight) || Cfg->Weight < 0.0f)
			{
				UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset: ItemId %s has invalid Weight"), *ItemId);
				return false;
			}
			ItemConfig = *Cfg;
			return true;
		}
		UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset::GetItemConfigByItemId: ItemId %s not found"), *ItemId);
		return false;
	}

	bool GetItemTypeConfigByType(const FString& ItemTypeId, FItemTypeConfig& ItemTypeConfig) const
	{
		if (!ItemType)
		{
			UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset: ItemType data table is null"));
			return false;
		}
		if (const auto Cfg = ItemType->FindRow<FItemTypeConfig>(FName(ItemTypeId), "GetItemTypeConfigByType"))
		{
			ItemTypeConfig = *Cfg;
			return true;
		}
		UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset::GetItemTypeConfigByType: ItemType %s not found"), *ItemTypeId);
		return false;
	}

	bool GetRareConfigByRareValue(const int32 RareValue, FRareConfig& RareConfig) const
	{
		if (!Rare)
		{
			UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset: Rare data table is null"));
			return false;
		}
		if (const FRareConfig* Cfg = Rare->FindRow<FRareConfig>(
			FName(FString::FromInt(RareValue)), "GetRareConfigByRareValue", false))
		{
			RareConfig = *Cfg;
			return true;
		}
		for (const FName RowName : Rare->GetRowNames())
		{
			if (const FRareConfig* Cfg = Rare->FindRow<FRareConfig>(RowName, "GetRareConfigByRareValue", false);
				Cfg && Cfg->Value == RareValue)
			{
				RareConfig = *Cfg;
				return true;
			}
		}
		UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset::GetRareConfigByRareValue: Rare %d not found"), RareValue);
		return false;
	}

	bool GetRareConfigByItemId(const FString& ItemId, FRareConfig& RareConfig) const
	{
		FItemConfig ItemConfig;
		return GetItemConfigByItemId(ItemId, ItemConfig)
			&& GetRareConfigByRareValue(ItemConfig.Rare, RareConfig);
	}

	bool GetItemConfigsByItemId(const FString& ItemId, FItemConfig& ItemConfig, FItemTypeConfig& ItemTypeConfig, FRareConfig& RareConfig) const
	{
		return GetItemConfigByItemId(ItemId, ItemConfig)
			&& GetItemTypeConfigByType(ItemConfig.Type, ItemTypeConfig)
			&& GetRareConfigByRareValue(ItemConfig.Rare, RareConfig);
	}

	float GetRewardReadSecondsByItemId(const FString& ItemId) const
	{
		FRareConfig RareConfig;
		if (!GetRareConfigByItemId(ItemId, RareConfig))
		{
			return 0.0f;
		}
		if (!FMath::IsFinite(RareConfig.RewardReadSeconds) || RareConfig.RewardReadSeconds < 0.0f)
		{
			UE_LOG(LogTemp, Error, TEXT("ItemConfigDataAsset: ItemId %s has invalid RewardReadSeconds"), *ItemId);
			return 0.0f;
		}
		return RareConfig.RewardReadSeconds;
	}

	void ForEachItemConfig(const TFunction<void(const FItemConfig& ItemConfig, const FItemTypeConfig& ItemTypeConfig, const FRareConfig& RareConfig)>& Handler) const
	{
		if (!Item || !ItemType || !Rare || !Handler)
		{
			return;
		}
		for (const auto Key : Item->GetRowNames())
		{
			if (const auto Cfg = Item->FindRow<FItemConfig>(Key, "ForEachItemConfig"))
			{
				FItemTypeConfig ItemTypeConfig;
				const bool bItemType = GetItemTypeConfigByType(Cfg->Type, ItemTypeConfig);
				FRareConfig RareConfig;
				const bool bRare = GetRareConfigByRareValue(Cfg->Rare, RareConfig);
				if (bItemType && bRare)
				{
					Handler(*Cfg, ItemTypeConfig, RareConfig);
				}
			}
		}
	}

	void GetRandomItemsByType(const FName& Type, int32 MinItems, int32 MaxItems, int32 RareValue, TArray<FItemData>& Items) const
	{
		Items.Reset();
		if (!Item || !ItemType || !Rare || Type.IsNone())
		{
			return;
		}

		FItemTypeConfig UnusedTypeConfig;
		if (!GetItemTypeConfigByType(Type.ToString(), UnusedTypeConfig))
		{
			return;
		}

		struct FWeightedItem
		{
			FString ItemId;
			int32 Weight = 0;
		};

		TArray<FWeightedItem> Candidates;
		int32 TotalWeight = 0;
		ForEachItemConfig([&](const FItemConfig& ItemConfig, const FItemTypeConfig&, const FRareConfig& RareConfig)
		{
			if (ItemConfig.Type.Equals(Type.ToString()) && RareConfig.Value <= RareValue && RareConfig.Weight > 0)
			{
				const int32 SafeWeight = FMath::Min(RareConfig.Weight, MAX_int32 - TotalWeight);
				if (SafeWeight > 0)
				{
					Candidates.Add({ItemConfig.Id, SafeWeight});
					TotalWeight += SafeWeight;
				}
			}
		});

		if (Candidates.IsEmpty() || TotalWeight <= 0)
		{
			return;
		}

		const int32 SafeMinItems = FMath::Max(0, FMath::Min(MinItems, MaxItems));
		const int32 SafeMaxItems = FMath::Max(0, FMath::Max(MinItems, MaxItems));
		const int32 Count = FMath::RandRange(SafeMinItems, SafeMaxItems);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 RandomWeight = FMath::RandRange(1, TotalWeight);
			int32 AccumulatedWeight = 0;
			for (const FWeightedItem& Candidate : Candidates)
			{
				AccumulatedWeight += Candidate.Weight;
				if (RandomWeight <= AccumulatedWeight)
				{
					FItemData& NewItem = Items.AddDefaulted_GetRef();
					// 宝箱奖励会直接进入共享库存校验；为每个随机结果分配
					// 唯一槽位，避免多个奖励都使用 FItemData 的默认 0 号槽而
					// 在 Server_InitItem 中被当成重复存档项丢弃。
					NewItem.Slot = Items.Num() - 1;
					NewItem.ItemId = Candidate.ItemId;
					NewItem.Count = 1;
					break;
				}
			}
		}
	}

	int32 GetMaxWeight(int32 RareValue) const
	{
		if (!Rare)
		{
			return 0;
		}
		int32 Total = 0;
		for (const auto RareName : Rare->GetRowNames())
		{
			if (const auto RareConfig = Rare->FindRow<FRareConfig>(RareName, "GetMaxWeight"))
			{
				if (RareConfig->Value <= RareValue)
				{
					Total += RareConfig->Weight;
				}
			}
		}
		return Total;
	}

	int32 GetTotalValue(const FString& ItemId) const
	{
		if (FItemConfig ItemConfig; GetItemConfigByItemId(ItemId, ItemConfig))
		{
			return ItemConfig.TotalValue;
		}
		return 0;
	}
};
