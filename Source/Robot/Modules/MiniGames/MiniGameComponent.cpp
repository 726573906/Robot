#include "MiniGameComponent.h"

#include "MiniGameSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerState.h"

UMiniGameComponent::UMiniGameComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UMiniGameComponent::BeginPlay()
{
	Super::BeginPlay();
}

void UMiniGameComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(ThisClass, GameType, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, Phase, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, CurrentBet, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, LastReward, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, LastMultiplier, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, LastResultNumber, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, LastMatchCount, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, KenoDrawnNumbers, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, KenoSelectedNumbers, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, StockValue, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, StockInvested, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, StockEntryValue, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(ThisClass, StockElapsedSeconds, COND_OwnerOnly);
}

void UMiniGameComponent::Req_EnterGame(const EMiniGameType InGameType)
{
	if (!IsValid(GetOwner()) || InGameType == EMiniGameType::None)
	{
		BroadcastResult(EMiniGameResult::InvalidRequest);
		return;
	}
	Req_EnterGameOnServer(InGameType);
}

void UMiniGameComponent::Req_ExitGame() { Req_ExitGameOnServer(); }
void UMiniGameComponent::Req_StartGame() { Req_StartGameOnServer(); }
void UMiniGameComponent::Req_EndGame() { Req_EndGameOnServer(); }
void UMiniGameComponent::Req_ResetGame() { Req_ResetGameOnServer(); }
void UMiniGameComponent::Req_PlaySlot(const int64 Bet) { Req_PlaySlotOnServer(Bet); }
void UMiniGameComponent::Req_PlayKeno(const int64 Bet, const TArray<int32>& SelectedNumbers)
{
	Req_PlayKenoOnServer(Bet, SelectedNumbers);
}
void UMiniGameComponent::Req_PlayRoulette(const int64 Bet, const int32 Number)
{
	Req_PlayRouletteOnServer(Bet, Number);
}
void UMiniGameComponent::Req_StockInvest(const int64 Amount, const int32 Ratio)
{
	Req_StockInvestOnServer(Amount, Ratio);
}
void UMiniGameComponent::Req_StockWithdraw() { Req_StockWithdrawOnServer(); }

void UMiniGameComponent::Req_EnterGameOnServer_Implementation(const EMiniGameType InGameType)
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_EnterGame(this, InGameType);
	}
}

void UMiniGameComponent::Req_ExitGameOnServer_Implementation()
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_ExitGame(this);
	}
}

void UMiniGameComponent::Req_StartGameOnServer_Implementation()
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_StartGame(this);
	}
}

void UMiniGameComponent::Req_EndGameOnServer_Implementation()
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_EndGame(this);
	}
}

void UMiniGameComponent::Req_ResetGameOnServer_Implementation()
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_ResetGame(this);
	}
}

void UMiniGameComponent::Req_PlaySlotOnServer_Implementation(const int64 Bet)
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_PlaySlot(this, Bet);
	}
}

void UMiniGameComponent::Req_PlayKenoOnServer_Implementation(const int64 Bet,
	const TArray<int32>& SelectedNumbers)
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_PlayKeno(this, Bet, SelectedNumbers);
	}
}

void UMiniGameComponent::Req_PlayRouletteOnServer_Implementation(const int64 Bet, const int32 Number)
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_PlayRoulette(this, Bet, Number);
	}
}

void UMiniGameComponent::Req_StockInvestOnServer_Implementation(const int64 Amount, const int32 Ratio)
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_StockInvest(this, Amount, Ratio);
	}
}

void UMiniGameComponent::Req_StockWithdrawOnServer_Implementation()
{
	if (UMiniGameSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiniGameSubsystem>())
	{
		Subsystem->Server_StockWithdraw(this);
	}
}

void UMiniGameComponent::Client_MiniGameResult_Implementation(const EMiniGameResult Result)
{
	BroadcastResult(Result);
}

void UMiniGameComponent::BroadcastResult(const EMiniGameResult Result)
{
	OnMiniGameResult.Broadcast(Result);
}

void UMiniGameComponent::NotifyStateChanged()
{
	OnMiniGameStateChanged.Broadcast();
	if (AActor* Owner = GetOwner()) Owner->ForceNetUpdate();
}

void UMiniGameComponent::OnRep_GameState()
{
	NotifyStateChanged();
}
