#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "MiniGameComponent.generated.h"

class UMiniGameSubsystem;

UENUM(BlueprintType)
enum class EMiniGameType : uint8
{
	None,
	Slot,
	Keno,
	Roulette,
	Stock
};

UENUM(BlueprintType)
enum class EMiniGamePhase : uint8
{
	None,
	Entered,
	Running,
	Ended
};

UENUM(BlueprintType)
enum class EMiniGameResult : uint8
{
	Success,
	InvalidRequest,
	Busy,
	NotInGame,
	NotOwner,
	InsufficientFunds,
	InvalidSelection,
	NotRunning,
	SaveFailed,
	Locked
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnMiniGameResult, EMiniGameResult, Result);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnMiniGameStateChanged);

/** 玩家侧小游戏状态、RPC 和蓝图事件入口。 */
UCLASS(ClassGroup=(MiniGames), meta=(BlueprintSpawnableComponent))
class ROBOT_API UMiniGameComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()
	friend class UMiniGameSubsystem;

public:
	UMiniGameComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintCallable, Category="MiniGame")
	void Req_EnterGame(EMiniGameType GameType);
	UFUNCTION(BlueprintCallable, Category="MiniGame")
	void Req_ExitGame();
	UFUNCTION(BlueprintCallable, Category="MiniGame")
	void Req_StartGame();
	UFUNCTION(BlueprintCallable, Category="MiniGame")
	void Req_EndGame();
	UFUNCTION(BlueprintCallable, Category="MiniGame")
	void Req_ResetGame();

	UFUNCTION(BlueprintCallable, Category="MiniGame|Slot")
	void Req_PlaySlot(int64 Bet);
	UFUNCTION(BlueprintCallable, Category="MiniGame|Keno")
	void Req_PlayKeno(int64 Bet, const TArray<int32>& SelectedNumbers);
	UFUNCTION(BlueprintCallable, Category="MiniGame|Roulette")
	void Req_PlayRoulette(int64 Bet, int32 Number);
	UFUNCTION(BlueprintCallable, Category="MiniGame|Stock")
	void Req_StockInvest(int64 Amount, int32 Ratio);
	UFUNCTION(BlueprintCallable, Category="MiniGame|Stock")
	void Req_StockWithdraw();

	UFUNCTION(Client, Reliable)
	void Client_MiniGameResult(EMiniGameResult Result);

	UPROPERTY(BlueprintAssignable, Category="MiniGame")
	FOnMiniGameResult OnMiniGameResult;
	UPROPERTY(BlueprintAssignable, Category="MiniGame")
	FOnMiniGameStateChanged OnMiniGameStateChanged;

	UPROPERTY(ReplicatedUsing=OnRep_GameState, BlueprintReadOnly, Category="MiniGame")
	EMiniGameType GameType = EMiniGameType::None;
	UPROPERTY(ReplicatedUsing=OnRep_GameState, BlueprintReadOnly, Category="MiniGame")
	EMiniGamePhase Phase = EMiniGamePhase::None;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame")
	int64 CurrentBet = 0;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame")
	int64 LastReward = 0;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame")
	float LastMultiplier = 0.0f;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame")
	int32 LastResultNumber = 0;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame")
	int32 LastMatchCount = 0;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame")
	TArray<int32> KenoDrawnNumbers;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame")
	TArray<int32> KenoSelectedNumbers;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame|Stock")
	int32 StockValue = 100;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame|Stock")
	int64 StockInvested = 0;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame|Stock")
	int32 StockEntryValue = 100;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="MiniGame|Stock")
	float StockElapsedSeconds = 0.0f;

protected:
	virtual void BeginPlay() override;

private:
	UFUNCTION(Server, Reliable)
	void Req_EnterGameOnServer(EMiniGameType InGameType);
	UFUNCTION(Server, Reliable)
	void Req_ExitGameOnServer();
	UFUNCTION(Server, Reliable)
	void Req_StartGameOnServer();
	UFUNCTION(Server, Reliable)
	void Req_EndGameOnServer();
	UFUNCTION(Server, Reliable)
	void Req_ResetGameOnServer();
	UFUNCTION(Server, Reliable)
	void Req_PlaySlotOnServer(int64 Bet);
	UFUNCTION(Server, Reliable)
	void Req_PlayKenoOnServer(int64 Bet, const TArray<int32>& SelectedNumbers);
	UFUNCTION(Server, Reliable)
	void Req_PlayRouletteOnServer(int64 Bet, int32 Number);
	UFUNCTION(Server, Reliable)
	void Req_StockInvestOnServer(int64 Amount, int32 Ratio);
	UFUNCTION(Server, Reliable)
	void Req_StockWithdrawOnServer();

	void BroadcastResult(EMiniGameResult Result);
	void NotifyStateChanged();
	UFUNCTION()
	void OnRep_GameState();
};
