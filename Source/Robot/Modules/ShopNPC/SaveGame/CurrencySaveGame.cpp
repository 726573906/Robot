#include "CurrencySaveGame.h"

bool UCurrencySaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || Currency < 0 || StockEscrow < 0)
	{
		return false;
	}
	for (const FString& TransactionId : AppliedTransactions)
	{
		if (TransactionId.IsEmpty())
		{
			return false;
		}
	}
	for (const TPair<FString, int64>& Pair : AppliedTransactionDeltas)
	{
		if (Pair.Key.IsEmpty() || Pair.Value == 0 || Pair.Value == MIN_int64
			|| !AppliedTransactions.Contains(Pair.Key))
		{
			return false;
		}
	}
	for (const TPair<FString, FBankExchangeJournal>& Pair : PendingBankExchanges)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.TransactionId != Pair.Key || Pair.Value.Count <= 0)
		{
			return false;
		}
	}
	for (const TPair<FString, int64>& Pair : AppliedStockInvestments)
	{
		if (Pair.Key.IsEmpty() || Pair.Value <= 0 || Pair.Value == MIN_int64)
		{
			return false;
		}
	}
	for (const TPair<FString, FStockSettlementReceipt>& Pair : AppliedStockSettlements)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.Payout < 0 || Pair.Value.EscrowConsumed < 0)
		{
			return false;
		}
	}
	return true;
}
