#include "MiniGameSubsystem.h"

#include "MiniGameConfigDataAsset.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/ShopNPC/CurrencySubsystem.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "TimerManager.h"

namespace
{
	const FName MiniGameSaveParticipant(TEXT("MiniGame"));

	TArray<FSlotMultiplierConfig> DefaultSlotMultipliers()
	{
		return {
			{0.0f, 50},
			{1.0f, 30},
			{2.0f, 15},
			{5.0f, 5}
		};
	}

	TArray<FKenoMultiplierConfig> DefaultKenoMultipliers()
	{
		return {
			{0, 0.0f}, {1, 0.0f}, {2, 0.5f}, {3, 2.0f}, {4, 10.0f}, {5, 50.0f}
		};
	}

	TArray<FStockStepProbability> DefaultStockProbabilities()
	{
		// 正负步长总权重为 6:4，且步长绝对值越大权重越低。
		return {
			{1, 60}, {-1, 40}, {2, 30}, {-2, 20}, {3, 20}, {-3, 13},
			{4, 15}, {-4, 10}, {5, 12}, {-5, 8}, {6, 10}, {-6, 7},
			{7, 8}, {-7, 5}, {8, 7}, {-8, 5}, {9, 6}, {-9, 4},
			{10, 6}, {-10, 4}
		};
	}

	bool IsValidRatio(const int32 Ratio)
	{
		return Ratio == 1 || Ratio == 2 || Ratio == 5 || Ratio == 10
			|| Ratio == 100 || Ratio == 1000;
	}

	int64 SafeReward(const int64 Bet, const float Multiplier)
	{
		if (Bet <= 0 || !FMath::IsFinite(Multiplier) || Multiplier <= 0.0f)
		{
			return 0;
		}
		const double Value = static_cast<double>(Bet) * static_cast<double>(Multiplier);
		if (Value >= static_cast<double>(MAX_int64))
		{
			return MAX_int64;
		}
		return FMath::Max<int64>(0, FMath::FloorToInt64(Value));
	}

	int64 SafeDoubleToInt64(const double Value)
	{
		if (!FMath::IsFinite(Value) || Value <= 0.0)
		{
			return 0;
		}
		if (Value >= static_cast<double>(MAX_int64))
		{
			return MAX_int64;
		}
		return FMath::FloorToInt64(Value);
	}
}

void UMiniGameSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCurrencySubsystem>();
	BindServer(Collection);
}

void UMiniGameSubsystem::Deinitialize()
{
	if (GetWorld())
	{
		for (const TPair<FString, FTimerHandle>& Pair : StockTimers)
		{
			FTimerHandle Timer = Pair.Value;
			GetWorld()->GetTimerManager().ClearTimer(Timer);
		}
	}
	const TMap<FString, TWeakObjectPtr<UMiniGameComponent>> Components = ActiveComponents;
	for (const TPair<FString, TWeakObjectPtr<UMiniGameComponent>>& Pair : Components)
	{
		if (UMiniGameComponent* Component = Pair.Value.Get()) ReleaseActiveGame(Component);
	}
	ActiveComponents.Reset();
	ActiveGameTypes.Reset();
	PendingOperationUsers.Reset();
	StockTimers.Reset();
	Super::Deinitialize();
}

void UMiniGameSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	if (!Server)
	{
		return;
	}
	Server->RegisterSaveParticipant(MiniGameSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UMiniGameSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UMiniGameSubsystem::OnServerQuitGame);
}

ARobotPlayerState* UMiniGameSubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || !GetWorld() || !GetWorld()->GetGameState())
	{
		return nullptr;
	}
	for (APlayerState* PlayerState : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(PlayerState);
		if (RobotState && RobotPlayerIdentity::Matches(RobotState->GetUniqueId(), UserId))
		{
			return RobotState;
		}
	}
	return nullptr;
}

ARobotPlayerState* UMiniGameSubsystem::GetPlayerState(UMiniGameComponent* Component) const
{
	return Component ? Cast<ARobotPlayerState>(Component->GetOwner()) : nullptr;
}

FUniqueNetIdRepl UMiniGameSubsystem::GetUserId(UMiniGameComponent* Component) const
{
	if (const ARobotPlayerState* PlayerState = GetPlayerState(Component))
	{
		return PlayerState->GetUniqueId();
	}
	return FUniqueNetIdRepl();
}

bool UMiniGameSubsystem::IsServerComponent(UMiniGameComponent* Component) const
{
	return IsValid(Component) && IsValid(Component->GetOwner()) && Component->GetOwner()->HasAuthority()
		&& GetWorld() && GetWorld()->GetNetMode() != NM_Client;
}

bool UMiniGameSubsystem::IsActiveOwner(UMiniGameComponent* Component) const
{
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	const TWeakObjectPtr<UMiniGameComponent>* Active = ActiveComponents.Find(UserKey);
	return IsServerComponent(Component) && !UserKey.IsEmpty() && Active && Active->Get() == Component;
}

bool UMiniGameSubsystem::HasActiveGame(UMiniGameComponent* Component) const
{
	return ActiveComponents.Contains(RobotPlayerIdentity::MakeKey(GetUserId(Component)));
}

bool UMiniGameSubsystem::IsOperationPending(UMiniGameComponent* Component) const
{
	return PendingOperationUsers.Contains(RobotPlayerIdentity::MakeKey(GetUserId(Component)));
}

void UMiniGameSubsystem::SetOperationPending(UMiniGameComponent* Component, const bool bPending)
{
	const FString UserKey = RobotPlayerIdentity::MakeKey(GetUserId(Component));
	if (UserKey.IsEmpty()) return;
	if (bPending) PendingOperationUsers.Add(UserKey);
	else PendingOperationUsers.Remove(UserKey);
}

void UMiniGameSubsystem::SendResult(UMiniGameComponent* Component, const EMiniGameResult Result) const
{
	if (IsValid(Component))
	{
		Component->Client_MiniGameResult(Result);
	}
}

void UMiniGameSubsystem::SetInitialState(UMiniGameComponent* Component, const EMiniGameType GameType) const
{
	if (!Component)
	{
		return;
	}
	Component->GameType = GameType;
	Component->Phase = GameType == EMiniGameType::Stock ? EMiniGamePhase::Running : EMiniGamePhase::Entered;
	Component->CurrentBet = 0;
	Component->LastReward = 0;
	Component->LastMultiplier = 0.0f;
	Component->LastResultNumber = 0;
	Component->LastMatchCount = 0;
	Component->KenoDrawnNumbers.Reset();
	Component->KenoSelectedNumbers.Reset();
	Component->StockValue = 100;
	Component->StockInvested = 0;
	Component->StockEntryValue = 100;
	Component->StockElapsedSeconds = 0.0f;
	Component->NotifyStateChanged();
}

void UMiniGameSubsystem::ResetRoundState(UMiniGameComponent* Component) const
{
	if (!Component)
	{
		return;
	}
	const EMiniGameType GameType = Component->GameType;
	SetInitialState(Component, GameType);
	if (GameType != EMiniGameType::Stock)
	{
		Component->Phase = EMiniGamePhase::Entered;
	}
	Component->NotifyStateChanged();
}

void UMiniGameSubsystem::ReleaseActiveGame(UMiniGameComponent* Component)
{
	if (!IsActiveOwner(Component))
	{
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(GetUserId(Component));
	StopStockTimer(Component);
	if (ARobotPlayerState* PlayerState = GetPlayerState(Component))
	{
		PlayerState->Server_UnlockMiniGame();
	}
	if (Component)
	{
		Component->GameType = EMiniGameType::None;
		Component->Phase = EMiniGamePhase::None;
		Component->CurrentBet = 0;
		Component->StockInvested = 0;
		Component->NotifyStateChanged();
	}
	ActiveComponents.Remove(UserKey);
	ActiveGameTypes.Remove(UserKey);
	PendingOperationUsers.Remove(UserKey);
}

void UMiniGameSubsystem::Server_EnterGame(UMiniGameComponent* Component, const EMiniGameType GameType)
{
	if (!IsServerComponent(Component) || GameType == EMiniGameType::None)
	{
		SendResult(Component, EMiniGameResult::InvalidRequest);
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(GetUserId(Component));
	if (const TWeakObjectPtr<UMiniGameComponent>* Existing = ActiveComponents.Find(UserKey))
	{
		if (Existing->IsValid())
		{
			const bool bSameGame = Existing->Get() == Component && ActiveGameTypes.FindRef(UserKey) == GameType;
			SendResult(Component, bSameGame ? EMiniGameResult::Success : EMiniGameResult::Busy);
			return;
		}
		ActiveComponents.Remove(UserKey);
		ActiveGameTypes.Remove(UserKey);
		PendingOperationUsers.Remove(UserKey);
	}
	ARobotPlayerState* PlayerState = GetPlayerState(Component);
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	if (!PlayerState || !UserId.IsValid())
	{
		SendResult(Component, EMiniGameResult::InvalidRequest);
		return;
	}
	if (!PlayerState->CanPerformGameplayActions())
	{
		SendResult(Component, EMiniGameResult::Locked);
		return;
	}
	if (!PlayerState->Server_TryLockMiniGame())
	{
		SendResult(Component, EMiniGameResult::Locked);
		return;
	}
	ActiveComponents.Add(UserKey, Component);
	ActiveGameTypes.Add(UserKey, GameType);
	SetInitialState(Component, GameType);
	if (GameType == EMiniGameType::Stock)
	{
		StartStockTimer(Component);
	}
	SendResult(Component, EMiniGameResult::Success);
}

void UMiniGameSubsystem::Server_ExitGame(UMiniGameComponent* Component)
{
	if (!IsActiveOwner(Component))
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	ExitGameInternal(Component, [WeakThis = TWeakObjectPtr<UMiniGameSubsystem>(this), WeakComponent = TWeakObjectPtr<UMiniGameComponent>(Component)](const bool bSucceeded)
	{
		if (UMiniGameSubsystem* Subsystem = WeakThis.Get())
		{
			if (UMiniGameComponent* Current = WeakComponent.Get())
			{
				Subsystem->SendResult(Current, bSucceeded ? EMiniGameResult::Success : EMiniGameResult::SaveFailed);
			}
		}
	});
}

void UMiniGameSubsystem::ExitGameInternal(UMiniGameComponent* Component, const FMiniGameCurrencyCallback& Callback)
{
	if (!IsActiveOwner(Component))
	{
		if (Callback) Callback(false);
		return;
	}
	if (Component->GameType == EMiniGameType::Stock && Component->StockInvested > 0)
	{
		SettleStock(Component, true, false, Callback);
		return;
	}
	ReleaseActiveGame(Component);
	if (Callback) Callback(true);
}

void UMiniGameSubsystem::Server_StartGame(UMiniGameComponent* Component)
{
	if (!IsActiveOwner(Component))
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (Component->Phase == EMiniGamePhase::Ended || Component->Phase == EMiniGamePhase::None)
	{
		SendResult(Component, EMiniGameResult::NotRunning);
		return;
	}
	if (Component->Phase == EMiniGamePhase::Entered)
	{
		Component->Phase = EMiniGamePhase::Running;
		if (Component->GameType == EMiniGameType::Stock) StartStockTimer(Component);
		Component->NotifyStateChanged();
	}
	SendResult(Component, EMiniGameResult::Success);
}

void UMiniGameSubsystem::Server_EndGame(UMiniGameComponent* Component)
{
	if (!IsActiveOwner(Component))
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (Component->GameType == EMiniGameType::Stock && Component->StockInvested > 0)
	{
		SettleStock(Component, false, true);
		return;
	}
	StopStockTimer(Component);
	Component->Phase = EMiniGamePhase::Ended;
	Component->NotifyStateChanged();
	SendResult(Component, EMiniGameResult::Success);
}

void UMiniGameSubsystem::Server_ResetGame(UMiniGameComponent* Component)
{
	if (!IsActiveOwner(Component))
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (IsOperationPending(Component) || (Component->GameType == EMiniGameType::Stock && Component->Phase == EMiniGamePhase::Running))
	{
		SendResult(Component, EMiniGameResult::Busy);
		return;
	}
	ResetRoundState(Component);
	if (Component->GameType == EMiniGameType::Stock)
	{
		StartStockTimer(Component);
	}
	SendResult(Component, EMiniGameResult::Success);
}

void UMiniGameSubsystem::ApplyCurrencyDelta(UMiniGameComponent* Component, const int64 Delta,
	const FMiniGameCurrencyCallback& Callback)
{
	if (!IsActiveOwner(Component) || Delta == MIN_int64 || IsOperationPending(Component))
	{
		if (Callback) Callback(false);
		return;
	}
	if (Delta == 0)
	{
		if (Callback) Callback(true);
		return;
	}
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	UCurrencySubsystem* Currency = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	if (!Currency || !UserId.IsValid() || (Delta < 0 && !Currency->HasCurrency(UserId, -Delta)))
	{
		if (Callback) Callback(false);
		return;
	}
	SetOperationPending(Component, true);
	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	const TWeakObjectPtr<UMiniGameSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiniGameComponent> WeakComponent(Component);
	Currency->ApplyCurrencyTransaction(UserId, TransactionId, Delta,
		[WeakThis, WeakComponent, UserId, TransactionId, Callback](const bool bApplied)
		{
			UMiniGameSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			if (!bApplied)
			{
				Subsystem->SetOperationPending(WeakComponent.Get(), false);
				if (Callback) Callback(false);
				return;
			}
			UCurrencySubsystem* CurrencySubsystem = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
			if (!CurrencySubsystem)
			{
				Subsystem->SetOperationPending(WeakComponent.Get(), false);
				if (Callback) Callback(false);
				return;
			}
			CurrencySubsystem->FinalizeCurrencyTransaction(UserId, TransactionId,
				[WeakThis, WeakComponent, Callback](const bool bFinalized)
				{
					if (UMiniGameSubsystem* Current = WeakThis.Get())
					{
						Current->SetOperationPending(WeakComponent.Get(), false);
						if (Callback) Callback(bFinalized);
					}
				});
		});
}

void UMiniGameSubsystem::Server_PlaySlot(UMiniGameComponent* Component, const int64 Bet)
{
	if (!IsActiveOwner(Component) || Component->GameType != EMiniGameType::Slot)
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (Component->Phase != EMiniGamePhase::Running)
	{
		SendResult(Component, EMiniGameResult::NotRunning);
		return;
	}
	if (Bet <= 0 || IsOperationPending(Component))
	{
		SendResult(Component, IsOperationPending(Component) ? EMiniGameResult::Busy : EMiniGameResult::InvalidRequest);
		return;
	}
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	UCurrencySubsystem* Currency = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	if (!Currency || !Currency->HasCurrency(UserId, Bet))
	{
		SendResult(Component, EMiniGameResult::InsufficientFunds);
		return;
	}
	const float Multiplier = ResolveSlotMultiplier();
	const int64 Reward = SafeReward(Bet, Multiplier);
	FinishOneShotGame(Component, Bet, Reward, Multiplier, 0, 0, TArray<int32>(), TArray<int32>());
}

void UMiniGameSubsystem::Server_PlayKeno(UMiniGameComponent* Component, const int64 Bet,
	const TArray<int32>& SelectedNumbers)
{
	if (!IsActiveOwner(Component) || Component->GameType != EMiniGameType::Keno)
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (Component->Phase != EMiniGamePhase::Running)
	{
		SendResult(Component, EMiniGameResult::NotRunning);
		return;
	}
	TArray<int32> UniqueSelection;
	for (const int32 Number : SelectedNumbers)
	{
		if (Number < 1 || Number > 25 || UniqueSelection.Contains(Number))
		{
			SendResult(Component, EMiniGameResult::InvalidSelection);
			return;
		}
		UniqueSelection.Add(Number);
	}
	if (Bet <= 0 || UniqueSelection.Num() != 5 || IsOperationPending(Component))
	{
		SendResult(Component, IsOperationPending(Component) ? EMiniGameResult::Busy : EMiniGameResult::InvalidSelection);
		return;
	}
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	UCurrencySubsystem* Currency = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	if (!Currency || !Currency->HasCurrency(UserId, Bet))
	{
		SendResult(Component, EMiniGameResult::InsufficientFunds);
		return;
	}
	TArray<int32> DrawnNumbers;
	while (DrawnNumbers.Num() < 5)
	{
		const int32 Number = FMath::RandRange(1, 25);
		if (!DrawnNumbers.Contains(Number)) DrawnNumbers.Add(Number);
	}
	int32 Matches = 0;
	for (const int32 Number : UniqueSelection)
	{
		if (DrawnNumbers.Contains(Number)) ++Matches;
	}
	const float Multiplier = ResolveKenoMultiplier(Matches);
	FinishOneShotGame(Component, Bet, SafeReward(Bet, Multiplier), Multiplier, 0, Matches,
		DrawnNumbers, UniqueSelection);
}

void UMiniGameSubsystem::Server_PlayRoulette(UMiniGameComponent* Component, const int64 Bet, const int32 Number)
{
	if (!IsActiveOwner(Component) || Component->GameType != EMiniGameType::Roulette)
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (Component->Phase != EMiniGamePhase::Running)
	{
		SendResult(Component, EMiniGameResult::NotRunning);
		return;
	}
	if (Number < 1 || Number > 8)
	{
		SendResult(Component, EMiniGameResult::InvalidSelection);
		return;
	}
	if (Bet <= 0 || IsOperationPending(Component))
	{
		SendResult(Component, IsOperationPending(Component) ? EMiniGameResult::Busy : EMiniGameResult::InvalidRequest);
		return;
	}
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	UCurrencySubsystem* Currency = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	if (!Currency || !Currency->HasCurrency(UserId, Bet))
	{
		SendResult(Component, EMiniGameResult::InsufficientFunds);
		return;
	}
	const int32 DrawnNumber = FMath::RandRange(1, 8);
	constexpr int32 ConfiguredMultiplier = 2;
	const float Multiplier = DrawnNumber == Number ? static_cast<float>(ConfiguredMultiplier) : 0.0f;
	FinishOneShotGame(Component, Bet, DrawnNumber == Number ? SafeReward(Bet, Multiplier) : 0,
		Multiplier, DrawnNumber, 0, TArray<int32>(), TArray<int32>());
}

void UMiniGameSubsystem::FinishOneShotGame(UMiniGameComponent* Component, const int64 Bet, const int64 Reward,
	const float Multiplier, const int32 ResultNumber, const int32 MatchCount,
	const TArray<int32>& DrawnNumbers, const TArray<int32>& SelectedNumbers)
{
	if (Reward > MAX_int64 - Bet)
	{
		SendResult(Component, EMiniGameResult::InvalidRequest);
		return;
	}
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	UCurrencySubsystem* Currency = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	// 开奖前必须校验完整下注额。不能只校验最终净亏损，否则中奖结果会允许玩家
	// 使用超过余额的下注额并直接获得净收益。
	if (!Currency || !Currency->HasCurrency(UserId, Bet))
	{
		SendResult(Component, EMiniGameResult::InsufficientFunds);
		return;
	}
	const int64 Delta = Reward - Bet;
	const TWeakObjectPtr<UMiniGameSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiniGameComponent> WeakComponent(Component);
	ApplyCurrencyDelta(Component, Delta, [WeakThis, WeakComponent, Bet, Reward, Multiplier, ResultNumber, MatchCount,
		DrawnNumbers, SelectedNumbers](const bool bSucceeded)
	{
		UMiniGameSubsystem* Subsystem = WeakThis.Get();
		UMiniGameComponent* Current = WeakComponent.Get();
		if (!Subsystem || !Current)
		{
			return;
		}
		if (!bSucceeded)
		{
			Subsystem->SendResult(Current, EMiniGameResult::SaveFailed);
			return;
		}
		Current->CurrentBet = Bet;
		Current->LastReward = Reward;
		Current->LastMultiplier = Multiplier;
		Current->LastResultNumber = ResultNumber;
		Current->LastMatchCount = MatchCount;
		Current->KenoDrawnNumbers = DrawnNumbers;
		Current->KenoSelectedNumbers = SelectedNumbers;
		Current->Phase = EMiniGamePhase::Ended;
		Current->NotifyStateChanged();
		Subsystem->SendResult(Current, EMiniGameResult::Success);
	});
}

void UMiniGameSubsystem::Server_StockInvest(UMiniGameComponent* Component, const int64 Amount, const int32 Ratio)
{
	if (!IsActiveOwner(Component) || Component->GameType != EMiniGameType::Stock)
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (Component->Phase != EMiniGamePhase::Running || Amount <= 0 || !IsValidRatio(Ratio))
	{
		SendResult(Component, Component->Phase != EMiniGamePhase::Running ? EMiniGameResult::NotRunning : EMiniGameResult::InvalidRequest);
		return;
	}
	if (IsOperationPending(Component) || Amount > MAX_int64 / Ratio)
	{
		SendResult(Component, IsOperationPending(Component) ? EMiniGameResult::Busy : EMiniGameResult::InvalidRequest);
		return;
	}
	const int64 Stake = Amount * Ratio;
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	UCurrencySubsystem* Currency = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	if (!Currency || !Currency->HasCurrency(UserId, Stake))
	{
		SendResult(Component, EMiniGameResult::InsufficientFunds);
		return;
	}
	const int64 OldInvested = Component->StockInvested;
	const int32 OldEntry = FMath::Clamp(Component->StockEntryValue, 1, 1000);
	if (OldInvested > MAX_int64 - Stake)
	{
		SendResult(Component, EMiniGameResult::InvalidRequest);
		return;
	}
	const TWeakObjectPtr<UMiniGameSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiniGameComponent> WeakComponent(Component);
	SetOperationPending(Component, true);
	// 每笔投资生成稳定事务号并贯穿异步链，重复回调/重启恢复不会重复扣款。
	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Currency->ApplyStockInvestment(UserId, TransactionId, Stake,
		[WeakThis, WeakComponent, Stake, OldInvested, OldEntry](const bool bSucceeded)
	{
		UMiniGameSubsystem* Subsystem = WeakThis.Get();
		UMiniGameComponent* Current = WeakComponent.Get();
		if (!Subsystem || !Current) return;
		Subsystem->SetOperationPending(Current, false);
		if (!bSucceeded)
		{
			Subsystem->SendResult(Current, EMiniGameResult::SaveFailed);
			return;
		}
		const int64 NewInvested = OldInvested + Stake;
		const double WeightedValue = static_cast<double>(OldInvested) * OldEntry
			+ static_cast<double>(Stake) * Current->StockValue;
		Current->StockInvested = NewInvested;
		Current->StockEntryValue = FMath::Clamp(static_cast<int32>(FMath::RoundToInt(WeightedValue / NewInvested)), 1, 1000);
		Current->CurrentBet = Stake;
		Current->NotifyStateChanged();
		Subsystem->SendResult(Current, EMiniGameResult::Success);
	});
}

void UMiniGameSubsystem::Server_StockWithdraw(UMiniGameComponent* Component)
{
	if (!IsActiveOwner(Component) || Component->GameType != EMiniGameType::Stock)
	{
		SendResult(Component, HasActiveGame(Component) ? EMiniGameResult::NotOwner : EMiniGameResult::NotInGame);
		return;
	}
	if (Component->Phase != EMiniGamePhase::Running || Component->StockInvested <= 0)
	{
		SendResult(Component, Component->Phase != EMiniGamePhase::Running ? EMiniGameResult::NotRunning : EMiniGameResult::InvalidRequest);
		return;
	}
	if (IsOperationPending(Component))
	{
		SendResult(Component, EMiniGameResult::Busy);
		return;
	}
	const int64 Invested = Component->StockInvested;
	const int32 EntryValue = FMath::Max(1, Component->StockEntryValue);
	const int64 Payout = SafeDoubleToInt64(static_cast<double>(Invested) * Component->StockValue / EntryValue);
	const FUniqueNetIdRepl UserId = GetUserId(Component);
	UCurrencySubsystem* Currency = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	if (!Currency || !UserId.IsValid())
	{
		SendResult(Component, EMiniGameResult::InvalidRequest);
		return;
	}
	const TWeakObjectPtr<UMiniGameSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiniGameComponent> WeakComponent(Component);
	SetOperationPending(Component, true);
	// 每笔结算生成稳定事务号并贯穿异步链，重复回调/重启恢复不会重复派彩。
	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Currency->SettleStockInvestment(UserId, TransactionId, Payout,
		[WeakThis, WeakComponent, Payout](const bool bSucceeded)
	{
		UMiniGameSubsystem* Subsystem = WeakThis.Get();
		UMiniGameComponent* Current = WeakComponent.Get();
		if (!Subsystem || !Current) return;
		Subsystem->SetOperationPending(Current, false);
		if (!bSucceeded)
		{
			Subsystem->SendResult(Current, EMiniGameResult::SaveFailed);
			return;
		}
		Current->StockInvested = 0;
		Current->StockEntryValue = Current->StockValue;
		Current->LastReward = Payout;
		Current->NotifyStateChanged();
		Subsystem->SendResult(Current, EMiniGameResult::Success);
	});
}

void UMiniGameSubsystem::StartStockTimer(UMiniGameComponent* Component)
{
	if (!Component || !GetWorld()) return;
	StopStockTimer(Component);
	const FString UserKey = RobotPlayerIdentity::MakeKey(GetUserId(Component));
	if (UserKey.IsEmpty()) return;
	FTimerHandle& Timer = StockTimers.FindOrAdd(UserKey);
	const TWeakObjectPtr<UMiniGameSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiniGameComponent> WeakComponent(Component);
	GetWorld()->GetTimerManager().SetTimer(Timer,
		[WeakThis, WeakComponent, UserKey]()
		{
			if (UMiniGameSubsystem* Subsystem = WeakThis.Get())
			{
				if (!WeakComponent.IsValid())
				{
					if (FTimerHandle* Existing = Subsystem->StockTimers.Find(UserKey))
					{
						if (Subsystem->GetWorld())
						{
							Subsystem->GetWorld()->GetTimerManager().ClearTimer(*Existing);
						}
						Subsystem->StockTimers.Remove(UserKey);
					}
					return;
				}
				Subsystem->AdvanceStock(WeakComponent);
			}
		}, 3.0f, true);
}

void UMiniGameSubsystem::StopStockTimer(UMiniGameComponent* Component)
{
	const FString UserKey = RobotPlayerIdentity::MakeKey(GetUserId(Component));
	if (FTimerHandle* Timer = StockTimers.Find(UserKey))
	{
		if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(*Timer);
		StockTimers.Remove(UserKey);
	}
}

void UMiniGameSubsystem::AdvanceStock(const TWeakObjectPtr<UMiniGameComponent> WeakComponent)
{
	UMiniGameComponent* Component = WeakComponent.Get();
	const FString UserKey = RobotPlayerIdentity::MakeKey(GetUserId(Component));
	if (!Component || ActiveGameTypes.FindRef(UserKey) != EMiniGameType::Stock
		|| Component->Phase != EMiniGamePhase::Running)
	{
		StopStockTimer(Component);
		return;
	}
	if (IsOperationPending(Component))
	{
		return;
	}
	Component->StockElapsedSeconds = FMath::Min(300.0f, Component->StockElapsedSeconds + 3.0f);
	Component->StockValue = FMath::Clamp(Component->StockValue + ResolveStockStep(), 0, 1000);
	Component->NotifyStateChanged();
	if (Component->StockValue <= 0 || Component->StockValue >= 1000 || Component->StockElapsedSeconds >= 300.0f)
	{
		SettleStock(Component, false, true);
	}
}

void UMiniGameSubsystem::SettleStock(UMiniGameComponent* Component, const bool bReleaseAfter,
	const bool bNotifyResult, const FMiniGameCurrencyCallback& Callback)
{
	if (!IsActiveOwner(Component) || Component->GameType != EMiniGameType::Stock)
	{
		if (Callback) Callback(false);
		return;
	}
	StopStockTimer(Component);
	const int64 Invested = Component->StockInvested;
	const int32 EntryValue = FMath::Max(1, Component->StockEntryValue);
	const int64 Payout = Invested > 0
		? SafeDoubleToInt64(static_cast<double>(Invested) * Component->StockValue / EntryValue) : 0;
	if (Invested <= 0)
	{
		Component->Phase = EMiniGamePhase::Ended;
		Component->NotifyStateChanged();
		if (bNotifyResult) SendResult(Component, EMiniGameResult::Success);
		if (bReleaseAfter) ReleaseActiveGame(Component);
		if (Callback) Callback(true);
		return;
	}
	const TWeakObjectPtr<UMiniGameSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiniGameComponent> WeakComponent(Component);
	UCurrencySubsystem* Currency = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	if (!Currency)
	{
		if (bNotifyResult) SendResult(Component, EMiniGameResult::SaveFailed);
		if (Callback) Callback(false);
		return;
	}
	SetOperationPending(Component, true);
	// 每笔结算生成稳定事务号并贯穿异步链，重复回调/重启恢复不会重复派彩。
	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Currency->SettleStockInvestment(GetUserId(Component), TransactionId, Payout,
		[WeakThis, WeakComponent, Payout, bReleaseAfter, bNotifyResult, Callback](const bool bSucceeded)
	{
		UMiniGameSubsystem* Subsystem = WeakThis.Get();
		UMiniGameComponent* Current = WeakComponent.Get();
		if (!Subsystem || !Current) return;
		Subsystem->SetOperationPending(Current, false);
		if (!bSucceeded)
		{
			if (bNotifyResult) Subsystem->SendResult(Current, EMiniGameResult::SaveFailed);
			if (Callback) Callback(false);
			return;
		}
		Current->StockInvested = 0;
		Current->StockEntryValue = Current->StockValue;
		Current->LastReward = Payout;
		Current->Phase = EMiniGamePhase::Ended;
		Current->NotifyStateChanged();
		if (bNotifyResult) Subsystem->SendResult(Current, EMiniGameResult::Success);
		if (bReleaseAfter) Subsystem->ReleaseActiveGame(Current);
		if (Callback) Callback(true);
	});
}

TArray<FSlotMultiplierConfig> UMiniGameSubsystem::GetSlotMultipliers()
{
	if (const UMiniGameConfigDataAsset* Config = GetMiniGameConfigDataAsset())
	{
		if (Config->SlotMultipliers.Num() > 0) return Config->SlotMultipliers;
	}
	return DefaultSlotMultipliers();
}

TArray<FKenoMultiplierConfig> UMiniGameSubsystem::GetKenoMultipliers()
{
	if (const UMiniGameConfigDataAsset* Config = GetMiniGameConfigDataAsset())
	{
		if (Config->KenoMultipliers.Num() > 0) return Config->KenoMultipliers;
	}
	return DefaultKenoMultipliers();
}

TArray<FStockStepProbability> UMiniGameSubsystem::GetStockProbabilities()
{
	if (const UMiniGameConfigDataAsset* Config = GetMiniGameConfigDataAsset())
	{
		if (Config->StockStepProbabilities.Num() > 0) return Config->StockStepProbabilities;
	}
	return DefaultStockProbabilities();
}

float UMiniGameSubsystem::ResolveSlotMultiplier()
{
	const TArray<FSlotMultiplierConfig> Configs = GetSlotMultipliers();
	int32 TotalWeight = 0;
	for (const FSlotMultiplierConfig& Config : Configs) TotalWeight += FMath::Max(0, Config.Weight);
	if (TotalWeight <= 0) return 0.0f;
	int32 Roll = FMath::RandRange(1, TotalWeight);
	for (const FSlotMultiplierConfig& Config : Configs)
	{
		const int32 Weight = FMath::Max(0, Config.Weight);
		if (Weight <= 0) continue;
		Roll -= Weight;
		if (Roll <= 0) return FMath::Max(0.0f, Config.Multiplier);
	}
	return 0.0f;
}

float UMiniGameSubsystem::ResolveKenoMultiplier(const int32 MatchCount)
{
	for (const FKenoMultiplierConfig& Config : GetKenoMultipliers())
	{
		if (Config.MatchCount == MatchCount) return FMath::Max(0.0f, Config.Multiplier);
	}
	return 0.0f;
}

int32 UMiniGameSubsystem::ResolveStockStep()
{
	const TArray<FStockStepProbability> Configs = GetStockProbabilities();
	int32 TotalWeight = 0;
	for (const FStockStepProbability& Config : Configs)
	{
		if (Config.Step >= -10 && Config.Step <= 10 && Config.Step != 0) TotalWeight += FMath::Max(0, Config.Weight);
	}
	if (TotalWeight <= 0) return 1;
	int32 Roll = FMath::RandRange(1, TotalWeight);
	for (const FStockStepProbability& Config : Configs)
	{
		if (Config.Step < -10 || Config.Step > 10 || Config.Step == 0) continue;
		const int32 Weight = FMath::Max(0, Config.Weight);
		if (Weight <= 0) continue;
		Roll -= Weight;
		if (Roll <= 0) return Config.Step;
	}
	return 1;
}

void UMiniGameSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		// 小游戏没有玩家存档，仍作为生命周期参与者立即完成加载。
		Server->CompletePlayerLoad(UserId, MiniGameSaveParticipant, true);
	}
}

void UMiniGameSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (const TWeakObjectPtr<UMiniGameComponent>* Active = ActiveComponents.Find(UserKey);
		Active && Active->IsValid())
	{
		// 弱引用服务器子系统，避免裸 this 在退出解绑后失效导致保存参与者回调丢失。
		const TWeakObjectPtr<UServerSubsystem> WeakServer(GetGameInstance()
			? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr);
		ExitGameInternal(Active->Get(), [WeakServer, UserId](const bool bSucceeded)
		{
			if (UServerSubsystem* Server = WeakServer.Get())
			{
				Server->CompletePlayerSave(UserId, MiniGameSaveParticipant, bSucceeded);
			}
		});
		return;
	}
	if (UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		if (FTimerHandle* Timer = StockTimers.Find(UserKey); Timer && GetWorld())
		{
			GetWorld()->GetTimerManager().ClearTimer(*Timer);
		}
		StockTimers.Remove(UserKey);
		ActiveComponents.Remove(UserKey);
		ActiveGameTypes.Remove(UserKey);
		PendingOperationUsers.Remove(UserKey);
		Server->CompletePlayerSave(UserId, MiniGameSaveParticipant, true);
	}
}

CONFIG_DATA_ASSET(UMiniGameSubsystem, MiniGameConfigDataAsset,
	UMiniGameConfigDataAsset::GetMiniGameConfigDataAssetName())

