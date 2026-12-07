
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/ShopNPC/Cfgs/ShopConfig.h"
#include "UObject/Object.h"
#include "ShopItem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FShopInventoryChanged, int32, NewInventory);

UCLASS(Blueprintable)
class ROBOT_API UShopItem : public UObject
{
	GENERATED_BODY()

public:
	void Init(FShopConfig ShopConfig)
	{
		Key = ShopConfig.Key;
		Inventory = ShopConfig.Limit;
		ItemId = ShopConfig.ItemId;
		Limit = ShopConfig.Limit > 0;
		Money = ShopConfig.Money;
		bUseNumericCurrency = ShopConfig.UsesNumericCurrency();
		Order = ShopConfig.Order;
	}

	void SetInventory(const int32 NewInventory)
	{
		Inventory = NewInventory;
		OnInventoryChanged.Broadcast(NewInventory);
	}

	/** OnInventoryChanged 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FShopInventoryChanged OnInventoryChanged;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Key;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Inventory = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString ItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	bool Limit = false;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Money;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	bool bUseNumericCurrency = false;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Order = 0;
};
