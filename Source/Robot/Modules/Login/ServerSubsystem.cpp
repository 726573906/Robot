// Fill out your copyright notice in the Description page of Project Settings.


#include "ServerSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "TimerManager.h"

void UServerSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(AutoSaveTimer);
		for (TPair<FString, FTimerHandle>& Pair : LifecycleTimeouts)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
	}
	LifecycleTimeouts.Empty();
	AutoSaveTimer.Invalidate();
	PlayerLifecycles.Empty();
	PlayerAccountIds.Empty();
	SaveParticipants.Empty();
	Super::Deinitialize();
}

void UServerSubsystem::RegisterSaveParticipant(const FName ParticipantName)
{
	if (ParticipantName.IsNone())
	{
		return;
	}
	if (!PlayerLifecycles.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("存档参与者必须在玩家登录前注册：%s"), *ParticipantName.ToString());
		return;
	}
	SaveParticipants.Add(ParticipantName);
}

bool UServerSubsystem::StartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝启动玩家生命周期：UserId 无效。"));
		return false;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (PlayerLifecycles.Contains(UserKey))
	{
		UE_LOG(LogTemp, Warning, TEXT("拒绝重复启动玩家生命周期：UserId=%s"), *UserKey);
		return false;
	}
	FRobotPlayerLifecycleRecord& Record = PlayerLifecycles.Add(UserKey);
	Record.UserId = UserId;
	Record.Generation = NextLifecycleGeneration++;
	if (NextLifecycleGeneration <= 0)
	{
		NextLifecycleGeneration = 1;
	}
	Record.State = ERobotPlayerLifecycleState::Loading;
	EnsureAutoSaveTimer();
	Record.PendingLoadParticipants = SaveParticipants;
	ArmLifecycleTimeout(UserKey, LoadTimeoutSeconds);
	const FRobotPlayerLifecycleContext PreviousContext = ActiveLifecycleContext;
	ActiveLifecycleContext = {UserKey, Record.Generation};
	OnServerStartGame.Broadcast(UserId);
	ActiveLifecycleContext = PreviousContext;

	if (FRobotPlayerLifecycleRecord* CurrentRecord = PlayerLifecycles.Find(UserKey))
	{
		if (CurrentRecord->State == ERobotPlayerLifecycleState::Loading && CurrentRecord->PendingLoadParticipants.IsEmpty())
		{
			CurrentRecord->State = ERobotPlayerLifecycleState::Ready;
			ClearLifecycleTimeout(UserKey);
			NotifyPlayerSaveLoadCompleted(UserId);
			OnServerPlayerReady.Broadcast(UserId, true);
		}
	}
	return true;
}

void UServerSubsystem::EnsureAutoSaveTimer()
{
	UWorld* World = GetWorld();
	if (!World || AutoSaveIntervalSeconds <= 0.0f || World->GetNetMode() == NM_Client
		|| World->GetTimerManager().IsTimerActive(AutoSaveTimer)) return;
	TWeakObjectPtr<UServerSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(AutoSaveTimer, FTimerDelegate::CreateLambda([WeakThis]()
	{
		if (UServerSubsystem* Subsystem = WeakThis.Get()) Subsystem->RequestAutoSaveAll();
	}), AutoSaveIntervalSeconds, true);
}

void UServerSubsystem::RequestAutoSaveAll()
{
	if (GetWorld() && GetWorld()->GetNetMode() == NM_Client) return;
	// 先让需要把运行态复制到 SaveGame 对象的模块完成内存同步，
	// 再由统一门面遍历已注册模块执行实际持久化，避免模块各自启动保存链。
	OnServerAutoSave.Broadcast(FUniqueNetIdRepl());
	USaveGameSubsystem::AutoSaveAllForUser(GetGameInstance(), FUniqueNetIdRepl());

	TArray<FUniqueNetIdRepl> ReadyUsers;
	for (const TPair<FString, FRobotPlayerLifecycleRecord>& Pair : PlayerLifecycles)
	{
		if (Pair.Value.State == ERobotPlayerLifecycleState::Ready && Pair.Value.UserId.IsValid())
		{
			ReadyUsers.Add(Pair.Value.UserId);
		}
	}
	for (const FUniqueNetIdRepl& UserId : ReadyUsers)
	{
		OnServerAutoSave.Broadcast(UserId);
		USaveGameSubsystem::AutoSaveAllForUser(GetGameInstance(), UserId);
	}
}

bool UServerSubsystem::QuitGame(const FUniqueNetIdRepl& UserId, const bool bPlayerCanRemainConnected)
{
	if (!UserId.IsValid())
	{
		return false;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record)
	{
		return false;
	}
	switch (Record->State)
	{
	case ERobotPlayerLifecycleState::Loading:
	case ERobotPlayerLifecycleState::LoadingFailed:
		Record->State = bPlayerCanRemainConnected
			? ERobotPlayerLifecycleState::LoadingExitRequested
			: ERobotPlayerLifecycleState::LoadingDisconnectRequested;
		return true;
	case ERobotPlayerLifecycleState::LoadingExitRequested:
		// 网络断线高于主动退出：连接已经不存在，加载完成后只能走断线保存和离线清理。
		// 不能继续保留“保存失败后留在世界”的语义，否则没有 Controller 的生命周期会永久残留。
		if (!bPlayerCanRemainConnected)
		{
			Record->State = ERobotPlayerLifecycleState::LoadingDisconnectRequested;
		}
		return true;
	case ERobotPlayerLifecycleState::LoadingDisconnectRequested:
		return !bPlayerCanRemainConnected;
	case ERobotPlayerLifecycleState::Ready:
	case ERobotPlayerLifecycleState::SaveFailed:
		BeginSaving(UserKey, bPlayerCanRemainConnected
			? ERobotPlayerLifecycleState::SavingForExit
			: ERobotPlayerLifecycleState::SavingForDisconnect);
		return true;
	case ERobotPlayerLifecycleState::SavingForExit:
		if (!bPlayerCanRemainConnected)
		{
			// 不重启已经在途的保存，也不丢弃参与者集合；只把完成策略切换为断线。
			// 后续无论保存成功、失败还是超时，都必须释放玩家生命周期，绝不等待已消失的客户端重试。
			Record->State = ERobotPlayerLifecycleState::SavingForDisconnect;
			return true;
		}
		return false;
	case ERobotPlayerLifecycleState::SavingForExitFailed:
		if (!bPlayerCanRemainConnected)
		{
			Record->State = ERobotPlayerLifecycleState::SavingForDisconnectFailed;
			return true;
		}
		return false;
	case ERobotPlayerLifecycleState::SavingForDisconnect:
	case ERobotPlayerLifecycleState::SavingForDisconnectFailed:
		// Logout 可能被网络层重复通知；断线流程必须幂等，不能重复建立保存链。
		return !bPlayerCanRemainConnected;
	default:
		return false;
	}
}

void UServerSubsystem::DeferUntilPlayerOffline(const FUniqueNetIdRepl& UserId, TFunction<void()> Action)
{
	if (!UserId.IsValid() || !Action) return;
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(RobotPlayerIdentity::MakeKey(UserId));
	if (!Record || (Record->State != ERobotPlayerLifecycleState::SavingForExit
		&& Record->State != ERobotPlayerLifecycleState::SavingForExitFailed
		&& Record->State != ERobotPlayerLifecycleState::SavingForDisconnect
		&& Record->State != ERobotPlayerLifecycleState::SavingForDisconnectFailed)) return;
	Record->DeferredOfflineActions.Add(MoveTemp(Action));
}

bool UServerSubsystem::IsPlayerActive(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() && PlayerLifecycles.Contains(RobotPlayerIdentity::MakeKey(UserId));
}

bool UServerSubsystem::IsPlayerReady(const FUniqueNetIdRepl& UserId) const
{
	return GetPlayerLifecycleState(UserId) == ERobotPlayerLifecycleState::Ready;
}

ERobotPlayerLifecycleState UServerSubsystem::GetPlayerLifecycleState(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid())
	{
		if (const FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(RobotPlayerIdentity::MakeKey(UserId)))
		{
			return Record->State;
		}
	}
	return ERobotPlayerLifecycleState::Offline;
}

bool UServerSubsystem::RegisterPlayerAccountId(const FUniqueNetIdRepl& PlatformUserId,
	const FString& PlayerAccountId)
{
	if (!PlatformUserId.IsValid() || !RobotPlayerIdentity::IsValidServerPlayerId(PlayerAccountId))
	{
		return false;
	}
	const FString PlatformKey = RobotPlayerIdentity::MakeKey(PlatformUserId);
	if (!PlayerLifecycles.Contains(PlatformKey))
	{
		return false;
	}
	if (const FString* Existing = PlayerAccountIds.Find(PlatformKey))
	{
		return *Existing == PlayerAccountId;
	}
	for (const TPair<FString, FString>& Pair : PlayerAccountIds)
	{
		if (Pair.Value == PlayerAccountId && Pair.Key != PlatformKey)
		{
			UE_LOG(LogTemp, Error, TEXT("拒绝重复绑定玩家身份：PlayerAccountId=%s"), *PlayerAccountId);
			return false;
		}
	}
	PlayerAccountIds.Add(PlatformKey, PlayerAccountId);
	if (FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(PlatformKey))
	{
		Record->PlayerAccountId = PlayerAccountId;
	}
	return true;
}

FString UServerSubsystem::GetPlayerAccountId(const FUniqueNetIdRepl& PlatformUserId) const
{
	if (!PlatformUserId.IsValid())
	{
		return FString();
	}
	if (const FString* AccountId = PlayerAccountIds.Find(RobotPlayerIdentity::MakeKey(PlatformUserId)))
	{
		return *AccountId;
	}
	return FString();
}

FUniqueNetIdRepl UServerSubsystem::GetPlatformUserId(const FString& PlayerAccountId) const
{
	if (!RobotPlayerIdentity::IsValidServerPlayerId(PlayerAccountId))
	{
		return FUniqueNetIdRepl();
	}
	for (const TPair<FString, FRobotPlayerLifecycleRecord>& Pair : PlayerLifecycles)
	{
		if (Pair.Value.PlayerAccountId == PlayerAccountId)
		{
			return Pair.Value.UserId;
		}
	}
	return FUniqueNetIdRepl();
}

void UServerSubsystem::CompletePlayerLoad(const FUniqueNetIdRepl& UserId, const FName ParticipantName, const bool bSucceeded)
{
	if (!UserId.IsValid() || ParticipantName.IsNone())
	{
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || (ActiveLifecycleContext.IsValid() && ActiveLifecycleContext.UserKey == UserKey
		&& ActiveLifecycleContext.Generation != Record->Generation)
		|| (Record->State != ERobotPlayerLifecycleState::Loading
			&& Record->State != ERobotPlayerLifecycleState::LoadingFailed
			&& Record->State != ERobotPlayerLifecycleState::LoadingExitRequested
			&& Record->State != ERobotPlayerLifecycleState::LoadingDisconnectRequested)
		|| Record->PendingLoadParticipants.Remove(ParticipantName) == 0)
	{
		return;
	}
	if (!bSucceeded && Record->State == ERobotPlayerLifecycleState::Loading)
	{
		Record->State = ERobotPlayerLifecycleState::LoadingFailed;
	}
	if (!Record->PendingLoadParticipants.IsEmpty())
	{
		return;
	}
	if (Record->State == ERobotPlayerLifecycleState::LoadingExitRequested)
	{
		BeginSaving(UserKey, ERobotPlayerLifecycleState::SavingForExit);
		return;
	}
	if (Record->State == ERobotPlayerLifecycleState::LoadingDisconnectRequested)
	{
		BeginSaving(UserKey, ERobotPlayerLifecycleState::SavingForDisconnect);
		return;
	}
	if (Record->State == ERobotPlayerLifecycleState::LoadingFailed)
	{
		FailPlayerLoading(UserKey, FText::FromString(TEXT("玩家数据加载失败，请重新连接。")));
		return;
	}
	const FString BoundAccountId = GetPlayerAccountId(UserId);
	if (!RobotPlayerIdentity::IsValidServerPlayerId(BoundAccountId)
		|| !USaveGameSubsystem::ValidateAllLoadedPlayerIdentities(GetGameInstance(), UserId, BoundAccountId))
	{
		FailPlayerLoading(UserKey,
			FText::FromString(TEXT("玩家存档永久身份校验失败，请联系管理员处理冲突存档。")));
		return;
	}
	Record->State = ERobotPlayerLifecycleState::Ready;
	ClearLifecycleTimeout(UserKey);
	NotifyPlayerSaveLoadCompleted(UserId);
	OnServerPlayerReady.Broadcast(UserId, true);
}

void UServerSubsystem::NotifyPlayerSaveLoadCompleted(const FUniqueNetIdRepl& UserId) const
{
	if (!GetWorld() || !UserId.IsValid())
	{
		return;
	}
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		ARobotPlayerController* Controller = Cast<ARobotPlayerController>(It->Get());
		if (!Controller || !Controller->PlayerState
			|| !RobotPlayerIdentity::Matches(Controller->PlayerState->GetUniqueId(), UserId))
		{
			continue;
		}
		// 这个事件表示：世界数据已经拉取、所有模块已经完成一次性加载、
		// SaveGame 完整性校验已结束。客户端此时展示角色界面，收到 Ready 后再进入世界。
		Controller->NotifyClientPrompt(TEXT("Save.LoadCompleted"),
			NSLOCTEXT("RobotSaveGame", "LoadCompleted",
				"存档加载并完成完整性校验，正在进入角色界面；确认后进入游戏世界。"),
			ERobotPromptSeverity::Info);
		break;
	}
}

void UServerSubsystem::BeginSaving(const FString& UserKey,
	const ERobotPlayerLifecycleState SavingState)
{
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || (SavingState != ERobotPlayerLifecycleState::SavingForExit
		&& SavingState != ERobotPlayerLifecycleState::SavingForDisconnect))
	{
		return;
	}
	Record->State = SavingState;
	// 每次退出保存都是独立代次；主动退出失败后再次保存时，上一代迟到回调不能
	// 消耗新一代的参与者集合。
	Record->Generation = NextLifecycleGeneration++;
	if (NextLifecycleGeneration <= 0) NextLifecycleGeneration = 1;
	Record->DeferredOfflineActions.Reset();
	Record->PendingSaveParticipants = SaveParticipants;
	ArmLifecycleTimeout(UserKey, SaveTimeoutSeconds);
	const FUniqueNetIdRepl UserId = Record->UserId;
	const FRobotPlayerLifecycleContext PreviousContext = ActiveLifecycleContext;
	ActiveLifecycleContext = {UserKey, Record->Generation};
	OnServerQuitGame.Broadcast(UserId);
	ActiveLifecycleContext = PreviousContext;

	if (FRobotPlayerLifecycleRecord* CurrentRecord = PlayerLifecycles.Find(UserKey))
	{
		if ((CurrentRecord->State == ERobotPlayerLifecycleState::SavingForExit
			|| CurrentRecord->State == ERobotPlayerLifecycleState::SavingForDisconnect)
			&& CurrentRecord->PendingSaveParticipants.IsEmpty())
		{
			FinishPlayerOffline(UserKey, true,
				CurrentRecord->State == ERobotPlayerLifecycleState::SavingForExit);
		}
	}
}

void UServerSubsystem::CompletePlayerSave(const FUniqueNetIdRepl& UserId, const FName ParticipantName, const bool bSucceeded)
{
	if (!UserId.IsValid() || ParticipantName.IsNone())
	{
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || (ActiveLifecycleContext.IsValid() && ActiveLifecycleContext.UserKey == UserKey
		&& ActiveLifecycleContext.Generation != Record->Generation)
		|| (Record->State != ERobotPlayerLifecycleState::SavingForExit
			&& Record->State != ERobotPlayerLifecycleState::SavingForExitFailed
			&& Record->State != ERobotPlayerLifecycleState::SavingForDisconnect
			&& Record->State != ERobotPlayerLifecycleState::SavingForDisconnectFailed)
		|| Record->PendingSaveParticipants.Remove(ParticipantName) == 0)
	{
		return;
	}
	if (!bSucceeded)
	{
		if (Record->State == ERobotPlayerLifecycleState::SavingForExit)
		{
			Record->State = ERobotPlayerLifecycleState::SavingForExitFailed;
		}
		else if (Record->State == ERobotPlayerLifecycleState::SavingForDisconnect)
		{
			Record->State = ERobotPlayerLifecycleState::SavingForDisconnectFailed;
		}
	}
	if (Record->PendingSaveParticipants.IsEmpty())
	{
		ClearLifecycleTimeout(UserKey);
		if (Record->State == ERobotPlayerLifecycleState::SavingForExitFailed)
		{
			Record->State = ERobotPlayerLifecycleState::SaveFailed;
			NotifyExitSaveFailed(UserId,
				FText::FromString(TEXT("退出存档保存失败，当前内存数据仍保留。请再次点击退出以重新保存；保存成功前不会退出游戏。")));
			return;
		}
		const bool bSaveSucceeded = Record->State != ERobotPlayerLifecycleState::SavingForDisconnectFailed;
		const bool bReturnConnectedPlayer = Record->State == ERobotPlayerLifecycleState::SavingForExit;
		FinishPlayerOffline(UserKey, bSaveSucceeded, bReturnConnectedPlayer);
	}
}

void UServerSubsystem::FinishPlayerOffline(const FString& UserKey, const bool bSaveSucceeded,
	const bool bReturnConnectedPlayer)
{
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record) return;
	const FUniqueNetIdRepl UserId = Record->UserId;
	TArray<TFunction<void()>> OfflineActions = MoveTemp(Record->DeferredOfflineActions);
	ClearLifecycleTimeout(UserKey);
	PlayerLifecycles.Remove(UserKey);
	for (TFunction<void()>& Action : OfflineActions)
	{
		if (Action) Action();
	}
	OnServerPlayerOffline.Broadcast(UserId, bSaveSucceeded);

	if (!bReturnConnectedPlayer || !GetWorld()) return;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (!Controller || !Controller->PlayerState
			|| !RobotPlayerIdentity::Matches(Controller->PlayerState->GetUniqueId(), UserId)) continue;
		Controller->ClientReturnToMainMenuWithTextReason(
			FText::FromString(TEXT("存档保存成功，已安全退出当前世界。")));
		break;
	}
}

void UServerSubsystem::NotifyExitSaveFailed(const FUniqueNetIdRepl& UserId, const FText& Reason) const
{
	UE_LOG(LogTemp, Error, TEXT("%s UserId=%s"), *Reason.ToString(),
		*RobotPlayerIdentity::MakeKey(UserId));
	if (!GetWorld()) return;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		ARobotPlayerController* Controller = Cast<ARobotPlayerController>(It->Get());
		if (!Controller || !Controller->PlayerState
			|| !RobotPlayerIdentity::Matches(Controller->PlayerState->GetUniqueId(), UserId)) continue;
		Controller->NotifyClientPrompt(TEXT("Save.ExitSaveFailed"), Reason,
			ERobotPromptSeverity::Error);
		break;
	}
}

FRobotPlayerLifecycleContext UServerSubsystem::CaptureLifecycleContext(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid())
	{
		return ActiveLifecycleContext;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (ActiveLifecycleContext.IsValid() && ActiveLifecycleContext.UserKey == UserKey)
	{
		return ActiveLifecycleContext;
	}
	if (const FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey))
	{
		return {UserKey, Record->Generation};
	}
	return FRobotPlayerLifecycleContext();
}

void UServerSubsystem::ExecuteInLifecycleContext(const FRobotPlayerLifecycleContext& Context,
	TFunction<void()> Callback)
{
	if (!Callback)
	{
		return;
	}
	const FRobotPlayerLifecycleContext PreviousContext = ActiveLifecycleContext;
	ActiveLifecycleContext = Context;
	Callback();
	ActiveLifecycleContext = PreviousContext;
}

void UServerSubsystem::ArmLifecycleTimeout(const FString& UserKey, const float TimeoutSeconds)
{
	UWorld* World = GetWorld();
	if (!World || TimeoutSeconds <= 0.0f)
	{
		return;
	}
	ClearLifecycleTimeout(UserKey);
	FTimerHandle& TimerHandle = LifecycleTimeouts.FindOrAdd(UserKey);
	TWeakObjectPtr<UServerSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([WeakThis, UserKey]()
	{
		if (UServerSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->HandleLifecycleTimeout(UserKey);
		}
	}), TimeoutSeconds, false);
}

void UServerSubsystem::ClearLifecycleTimeout(const FString& UserKey)
{
	if (FTimerHandle* TimerHandle = LifecycleTimeouts.Find(UserKey))
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(*TimerHandle);
		}
		LifecycleTimeouts.Remove(UserKey);
	}
}

void UServerSubsystem::ExtendPlayerLoadTimeout(const FUniqueNetIdRepl& UserId, const float AdditionalSeconds)
{
	if (!UserId.IsValid() || AdditionalSeconds <= 0.0f) return;
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || (Record->State != ERobotPlayerLifecycleState::Loading
		&& Record->State != ERobotPlayerLifecycleState::LoadingFailed
		&& Record->State != ERobotPlayerLifecycleState::LoadingExitRequested
		&& Record->State != ERobotPlayerLifecycleState::LoadingDisconnectRequested)) return;
	ArmLifecycleTimeout(UserKey, FMath::Max(AdditionalSeconds, LoadTimeoutSeconds));
}

void UServerSubsystem::HandleLifecycleTimeout(const FString& UserKey)
{
	LifecycleTimeouts.Remove(UserKey);
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record)
	{
		return;
	}
	const FUniqueNetIdRepl UserId = Record->UserId;
	if (Record->State == ERobotPlayerLifecycleState::Loading
		|| Record->State == ERobotPlayerLifecycleState::LoadingFailed
		|| Record->State == ERobotPlayerLifecycleState::LoadingExitRequested
		|| Record->State == ERobotPlayerLifecycleState::LoadingDisconnectRequested)
	{
		TArray<FString> PendingNames;
		for (const FName Participant : Record->PendingLoadParticipants)
		{
			PendingNames.Add(Participant.ToString());
		}
		// 加载或恢复决定超时必须明确取消进入，不能把未完成存档的玩家放进世界。
		UE_LOG(LogTemp, Error, TEXT("玩家存档参与者加载或恢复决定超时，已取消进入。UserId=%s Pending=%s"),
			*UserKey, *FString::Join(PendingNames, TEXT(",")));
		if (Record->State == ERobotPlayerLifecycleState::LoadingExitRequested)
		{
			Record->PendingLoadParticipants.Empty();
			BeginSaving(UserKey, ERobotPlayerLifecycleState::SavingForExit);
			return;
		}
		if (Record->State == ERobotPlayerLifecycleState::LoadingDisconnectRequested)
		{
			Record->PendingLoadParticipants.Empty();
			BeginSaving(UserKey, ERobotPlayerLifecycleState::SavingForDisconnect);
			return;
		}
		FailPlayerLoading(UserKey, FText::FromString(TEXT("玩家存档加载或恢复确认超时，本次进入已取消。")));
		return;
	}
	if (Record->State == ERobotPlayerLifecycleState::SavingForExit
		|| Record->State == ERobotPlayerLifecycleState::SavingForExitFailed
		|| Record->State == ERobotPlayerLifecycleState::SavingForDisconnect
		|| Record->State == ERobotPlayerLifecycleState::SavingForDisconnectFailed)
	{
		TArray<FString> PendingNames;
		for (const FName Participant : Record->PendingSaveParticipants)
		{
			PendingNames.Add(Participant.ToString());
		}
		const bool bConnectedExit = Record->State == ERobotPlayerLifecycleState::SavingForExit
			|| Record->State == ERobotPlayerLifecycleState::SavingForExitFailed;
		UE_LOG(LogTemp, Error, TEXT("玩家存档保存超时。UserId=%s Pending=%s ConnectedExit=%d"),
			*UserKey, *FString::Join(PendingNames, TEXT(",")), bConnectedExit ? 1 : 0);
		Record->PendingSaveParticipants.Empty();
		if (bConnectedExit)
		{
			Record->State = ERobotPlayerLifecycleState::SaveFailed;
			NotifyExitSaveFailed(UserId,
				FText::FromString(TEXT("退出存档保存超时，当前内存数据仍保留。请再次点击退出以重新保存；保存成功前不会退出游戏。")));
			return;
		}
		USaveGameSubsystem::InvalidateCachedPlayerSaves(GetGameInstance(), UserId);
		FinishPlayerOffline(UserKey, false, false);
	}
}

void UServerSubsystem::FailPlayerLoading(const FString& UserKey, const FText& Reason)
{
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || (Record->State != ERobotPlayerLifecycleState::Loading
		&& Record->State != ERobotPlayerLifecycleState::LoadingFailed))
	{
		return;
	}
	ClearLifecycleTimeout(UserKey);
	Record->PendingLoadParticipants.Empty();
	Record->State = ERobotPlayerLifecycleState::LoadingDisconnectRequested;
	UE_LOG(LogTemp, Error, TEXT("%s UserId=%s"), *Reason.ToString(), *UserKey);
	BeginSaving(UserKey, ERobotPlayerLifecycleState::SavingForDisconnect);
	if (UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
		{
			APlayerController* PlayerController = Iterator->Get();
			if (PlayerController && PlayerController->PlayerState && PlayerController->PlayerState->GetUniqueId().IsValid()
				&& RobotPlayerIdentity::MakeKey(PlayerController->PlayerState->GetUniqueId()) == UserKey)
			{
				PlayerController->ClientReturnToMainMenuWithTextReason(Reason);
				break;
			}
		}
	}
}
