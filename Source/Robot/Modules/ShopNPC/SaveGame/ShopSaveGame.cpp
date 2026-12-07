// Fill out your copyright notice in the Description page of Project Settings.

#include "ShopSaveGame.h"

bool UShopSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || LastRefreshDay < 0)
	{
		return false;
	}
	for (const TPair<FString, int32>& Pair : InventoryByShopKey)
	{
		if (Pair.Key.IsEmpty() || Pair.Value < 0)
		{
			return false;
		}
	}
	for (const TPair<FString, FShopPurchaseJournal>& Pair : PendingPurchases)
	{
		const FShopPurchaseJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || Journal.NPCId.IsNone()
			|| Journal.ShopKey.IsEmpty()
			|| ((!Journal.bCostIsCurrency && (Journal.CostItemId.IsEmpty() || Journal.CostCount <= 0))
				|| (Journal.bCostIsCurrency && Journal.CurrencyCost <= 0))
			|| Journal.RewardItemId.IsEmpty() || Journal.RewardCount <= 0 || Journal.NewInventory < INDEX_NONE
			|| static_cast<uint8>(Journal.Phase) > static_cast<uint8>(EShopPurchasePhase::CurrencyCommitted))
		{
			return false;
		}
	}
	return true;
}
