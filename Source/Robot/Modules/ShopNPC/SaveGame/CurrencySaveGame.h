#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "CurrencySaveGame.generated.h"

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

	bool HasAppliedTransaction(const FString& TransactionId) const
	{
		return !TransactionId.IsEmpty() && AppliedTransactions.Contains(TransactionId);
	}

	void AddAppliedTransaction(const FString& TransactionId)
	{
		if (!TransactionId.IsEmpty())
		{
			AppliedTransactions.Add(TransactionId);
		}
	}

	void RemoveAppliedTransaction(const FString& TransactionId)
	{
		AppliedTransactions.Remove(TransactionId);
	}
};
