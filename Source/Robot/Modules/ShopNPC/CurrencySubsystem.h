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

	/** 校验物品是否属于货币类型；当前正式货币 ID 为 UItemID::GetMoney()。 */
	bool IsMoneyItem(const FString& ItemId) const;

	void InitializePlayerCurrency(ARobotPlayerState* PlayerState);

protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	void BindServer(FSubsystemCollectionBase& Collection);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);
};
