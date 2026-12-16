#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "CurrencySaveGame.generated.h"

/** 股票结算回执：记录本次派彩与消费的托管本金，用于幂等与失败补偿。 */
USTRUCT()
struct FStockSettlementReceipt
{
	GENERATED_BODY()

	UPROPERTY()
	int64 Payout = 0;
	UPROPERTY()
	int64 EscrowConsumed = 0;
};

USTRUCT()
struct FBankExchangeJournal
{
	GENERATED_BODY()

	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	bool bDeposit = false;
	UPROPERTY()
	int64 Count = 0;
	UPROPERTY()
	int32 MoneyItemValue = 0;
	UPROPERTY()
	bool bInventoryCommitted = false;
};

/** 玩家绑定的数值货币存档。货币独立于背包和死亡掉落存档。 */
UCLASS()
class ROBOT_API UCurrencySaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

public:
	virtual bool ValidateSaveData() const override;

	UPROPERTY()
	int64 Currency = 0;

	/** 已提交但尚未清理的货币事务，用于断线/重启恢复时保证幂等。 */
	UPROPERTY()
	TSet<FString> AppliedTransactions;
	/** 在途事务对应的原始货币增量；旧存档可能只有 AppliedTransactions。 */
	UPROPERTY()
	TMap<FString, int64> AppliedTransactionDeltas;
	/** 银行跨货币/背包存档事务；登录后依据两侧事务回执继续完成。 */
	UPROPERTY()
	TMap<FString, FBankExchangeJournal> PendingBankExchanges;
	/** 股票小游戏已扣除但尚未结算的本金；异常重启时原额退回。 */
	UPROPERTY()
	int64 StockEscrow = 0;
	/** 股票投资回执：事务号 -> 投入本金；重复调用不再重复扣款。 */
	UPROPERTY()
	TMap<FString, int64> AppliedStockInvestments;
	/** 股票结算回执：事务号 -> 派彩/消费托管；重复调用不再重复派彩。 */
	UPROPERTY()
	TMap<FString, FStockSettlementReceipt> AppliedStockSettlements;

	bool HasAppliedTransaction(const FString& TransactionId) const
	{
		return !TransactionId.IsEmpty() && AppliedTransactions.Contains(TransactionId);
	}

	void AddAppliedTransaction(const FString& TransactionId, const int64 Delta = 0)
	{
		if (!TransactionId.IsEmpty())
		{
			AppliedTransactions.Add(TransactionId);
			if (Delta != 0 && Delta != MIN_int64)
			{
				AppliedTransactionDeltas.Add(TransactionId, Delta);
			}
		}
	}

	bool GetAppliedTransactionDelta(const FString& TransactionId, int64& OutDelta) const
	{
		if (const int64* Delta = AppliedTransactionDeltas.Find(TransactionId))
		{
			OutDelta = *Delta;
			return true;
		}
		return false;
	}

	void RemoveAppliedTransaction(const FString& TransactionId)
	{
		AppliedTransactions.Remove(TransactionId);
		AppliedTransactionDeltas.Remove(TransactionId);
	}
};
