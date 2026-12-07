#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "MiniGameComponent.h"
#include "MiniGameConfig.h"
#include "MiniGameSubsystem.generated.h"

class ARobotPlayerState;
class UCurrencySubsystem;
class UMiniGameConfigDataAsset;

using FMiniGameCurrencyCallback = TFunction<void(bool)>;

/** 全局单人小游戏服务：同一服务器同一时间只允许一个玩家占用。 */
UCLASS()
class ROBOT_API UMiniGameSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	void Server_EnterGame(UMiniGameComponent* Component, EMiniGameType GameType);
	void Server_ExitGame(UMiniGameComponent* Component);
	void Server_StartGame(UMiniGameComponent* Component);
	void Server_EndGame(UMiniGameComponent* Component);
	void Server_ResetGame(UMiniGameComponent* Component);
	void Server_PlaySlot(UMiniGameComponent* Component, int64 Bet);
	void Server_PlayKeno(UMiniGameComponent* Component, int64 Bet, const TArray<int32>& SelectedNumbers);
	void Server_PlayRoulette(UMiniGameComponent* Component, int64 Bet, int32 Number);
	void Server_StockInvest(UMiniGameComponent* Component, int64 Amount, int32 Ratio);
	void Server_StockWithdraw(UMiniGameComponent* Component);

	UMiniGameConfigDataAsset* GetMiniGameConfigDataAsset();

private:
	void BindServer(FSubsystemCollectionBase& Collection);
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	ARobotPlayerState* GetPlayerState(UMiniGameComponent* Component) const;
	FUniqueNetIdRepl GetUserId(UMiniGameComponent* Component) const;
	bool IsActiveOwner(UMiniGameComponent* Component) const;
	bool IsServerComponent(UMiniGameComponent* Component) const;
	void SendResult(UMiniGameComponent* Component, EMiniGameResult Result) const;
	void SetInitialState(UMiniGameComponent* Component, EMiniGameType GameType) const;
	void ResetRoundState(UMiniGameComponent* Component) const;
	void ReleaseActiveGame(UMiniGameComponent* Component);
	void StartStockTimer(UMiniGameComponent* Component);
	void StopStockTimer();
	void AdvanceStock();
	void SettleStock(UMiniGameComponent* Component, bool bReleaseAfter, bool bNotifyResult,
		const FMiniGameCurrencyCallback& Callback = FMiniGameCurrencyCallback());
	void ExitGameInternal(UMiniGameComponent* Component, const FMiniGameCurrencyCallback& Callback);
	void ApplyCurrencyDelta(UMiniGameComponent* Component, int64 Delta,
		const FMiniGameCurrencyCallback& Callback);
	void FinishOneShotGame(UMiniGameComponent* Component, int64 Bet, int64 Reward, float Multiplier,
		int32 ResultNumber, int32 MatchCount, const TArray<int32>& DrawnNumbers,
		const TArray<int32>& SelectedNumbers);

	float ResolveSlotMultiplier();
	float ResolveKenoMultiplier(int32 MatchCount);
	int32 ResolveStockStep();
	TArray<FSlotMultiplierConfig> GetSlotMultipliers();
	TArray<FKenoMultiplierConfig> GetKenoMultipliers();
	TArray<FStockStepProbability> GetStockProbabilities();

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);

	TWeakObjectPtr<UMiniGameComponent> ActiveComponent;
	FUniqueNetIdRepl ActiveUserId;
	EMiniGameType ActiveGameType = EMiniGameType::None;
	bool bOperationPending = false;
	FTimerHandle StockTimer;
};
