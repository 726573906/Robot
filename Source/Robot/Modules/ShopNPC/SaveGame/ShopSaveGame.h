
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "ShopSaveGame.generated.h"

UENUM()
enum class EShopPurchasePhase : uint8
{
	Prepared = 0,
	InventoryCommitted = 1,
	CurrencyCommitted = 2
};

USTRUCT()
struct FShopPurchaseJournal
{
	GENERATED_BODY()
	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FName NPCId;
	UPROPERTY()
	FString ShopKey;
	UPROPERTY()
	FString CostItemId;
	UPROPERTY()
	bool bCostIsCurrency = false;
	UPROPERTY()
	int64 CurrencyCost = 0;
	UPROPERTY()
	int64 CostCount = 0;
	UPROPERTY()
	FString RewardItemId;
	UPROPERTY()
	int64 RewardCount = 0;
	UPROPERTY()
	int32 RewardValue = 0;
	UPROPERTY()
	int32 NewInventory = 0;
	UPROPERTY()
	EShopPurchasePhase Phase = EShopPurchasePhase::Prepared;
};

/**
 * 
 */
UCLASS()
class ROBOT_API UShopSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	TMap<FString, int32> InventoryByShopKey;
	UPROPERTY()
	int32 LastRefreshDay = 0;
	UPROPERTY()
	TMap<FString, FShopPurchaseJournal> PendingPurchases;

	int32 GetInventory(const FString& CompositeKey, const int32 DefaultValue) const
	{
		if (const int32* Value = InventoryByShopKey.Find(CompositeKey))
		{
			return FMath::Max(0, *Value);
		}
		return FMath::Max(0, DefaultValue);
	}

	void SetInventory(const FString& CompositeKey, const int32 Value)
	{
		if (!CompositeKey.IsEmpty())
		{
			InventoryByShopKey.Add(CompositeKey, FMath::Max(0, Value));
		}
	}
};
