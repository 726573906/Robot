#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "CurrencySubsystem.generated.h"

class ARobotPlayerState;

/** 数值货币服务：玩家绑定、独立存档，并提供可恢复的幂等事务接口。 */
UCLASS()
class ROBOT_API UCurrencySubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	int64 GetCurrency(const FUniqueNetIdRepl& UserId);
	bool IsCurrencyLoaded(const FUniqueNetIdRepl& UserId);
	bool HasCurrency(const FUniqueNetIdRepl& UserId, int64 Amount);
	/** 发放玩家绑定货币并立即持久化，供任务、奖励等系统使用。 */
	void GrantCurrency(const FUniqueNetIdRepl& UserId, int64 Amount,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	bool HasAppliedCurrencyTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId);

	/** 应用并持久化货币变化。相同 TransactionId 重复调用不会重复变更。 */
	void ApplyCurrencyTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		int64 Delta, const FRobotWriteSaveCallback& Callback);
	void FinalizeCurrencyTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback = FRobotWriteSaveCallback());
	void RollbackCurrencyTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		int64 Delta, const FRobotWriteSaveCallback& Callback);
	/** 跨货币/背包存档执行银行兑换，并持久化恢复日志。 */
	void ExecuteBankExchange(const FUniqueNetIdRepl& UserId, bool bDeposit, int64 Count,
		const FRobotWriteSaveCallback& Callback);
	/** 原子地把货币转入股票托管本金；TransactionId 保证重复调用不重复扣款。 */
	void ApplyStockInvestment(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		int64 Stake, const FRobotWriteSaveCallback& Callback);
	/** 原子地清空股票托管本金并发放结算金额；TransactionId 保证重复调用不重复派彩。 */
	void SettleStockInvestment(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		int64 Payout, const FRobotWriteSaveCallback& Callback);
	int64 GetStockEscrow(const FUniqueNetIdRepl& UserId);

	/** 校验物品是否属于货币类型；当前正式货币 ID 为 UItemID::GetMoney()。 */
	bool IsMoneyItem(const FString& ItemId) const;

	void InitializePlayerCurrency(ARobotPlayerState* PlayerState);

protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	FString MakePendingTransactionKey(const FUniqueNetIdRepl& UserId, const FString& TransactionId) const;
	/** 按玩家键在飞的银行兑换锁；防止双击产生两笔兑换日志。 */
	bool TryBeginBankExchange(const FUniqueNetIdRepl& UserId);
	void ReleaseBankExchangeLock(const FUniqueNetIdRepl& UserId);
	TMap<FString, int64> PendingTransactionDeltas;
	TMap<FString, TArray<FRobotWriteSaveCallback>> PendingTransactionCallbacks;
	TSet<FString> ActiveBankExchangeUsers;
	void ContinueBankExchange(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void AbortBankExchange(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void FinalizeBankExchange(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void RecoverPendingBankExchanges(const FUniqueNetIdRepl& UserId);
	void RecoverStockEscrow(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void BindServer(FSubsystemCollectionBase& Collection);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);
};
