#include "CurrencySaveGame.h"

bool UCurrencySaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData() || Currency < 0)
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
	return true;
}
