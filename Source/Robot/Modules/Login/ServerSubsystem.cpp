// Fill out your copyright notice in the Description page of Project Settings.


#include "ServerSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "TimerManager.h"

void UServerSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		for (TPair<FString, FTimerHandle>& Pair : LifecycleTimeouts)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
	}
	LifecycleTimeouts.Empty();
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
			OnServerPlayerReady.Broadcast(UserId, CurrentRecord->bLoadSucceeded);
		}
	}
	return true;
}

bool UServerSubsystem::QuitGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid())
	{
		return false;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || Record->State == ERobotPlayerLifecycleState::Saving || Record->bQuitRequested)
	{
		return false;
	}
	Record->bQuitRequested = true;
	if (Record->State == ERobotPlayerLifecycleState::Loading && !Record->PendingLoadParticipants.IsEmpty())
	{
		return true;
	}
	BeginSaving(UserKey);
	return true;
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
		|| Record->State != ERobotPlayerLifecycleState::Loading
		|| Record->PendingLoadParticipants.Remove(ParticipantName) == 0)
	{
		return;
	}
	Record->bLoadSucceeded &= bSucceeded;
	if (!Record->PendingLoadParticipants.IsEmpty())
	{
		return;
	}
	if (Record->bQuitRequested)
	{
		BeginSaving(UserKey);
		return;
	}
	if (!Record->bLoadSucceeded)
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
	OnServerPlayerReady.Broadcast(UserId, Record->bLoadSucceeded);
}

void UServerSubsystem::BeginSaving(const FString& UserKey)
{
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || Record->State == ERobotPlayerLifecycleState::Saving)
	{
		return;
	}
	Record->State = ERobotPlayerLifecycleState::Saving;
	Record->PendingSaveParticipants = SaveParticipants;
	ArmLifecycleTimeout(UserKey, SaveTimeoutSeconds);
	const FUniqueNetIdRepl UserId = Record->UserId;
	const FRobotPlayerLifecycleContext PreviousContext = ActiveLifecycleContext;
	ActiveLifecycleContext = {UserKey, Record->Generation};
	OnServerQuitGame.Broadcast(UserId);
	ActiveLifecycleContext = PreviousContext;

	if (FRobotPlayerLifecycleRecord* CurrentRecord = PlayerLifecycles.Find(UserKey))
	{
		if (CurrentRecord->State == ERobotPlayerLifecycleState::Saving && CurrentRecord->PendingSaveParticipants.IsEmpty())
		{
			const bool bSaveSucceeded = CurrentRecord->bSaveSucceeded;
			ClearLifecycleTimeout(UserKey);
			PlayerLifecycles.Remove(UserKey);
			OnServerPlayerOffline.Broadcast(UserId, bSaveSucceeded);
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
		|| (Record->State != ERobotPlayerLifecycleState::Saving
		&& Record->State != ERobotPlayerLifecycleState::SaveTimedOut)
		|| Record->PendingSaveParticipants.Remove(ParticipantName) == 0)
	{
		return;
	}
	Record->bSaveSucceeded &= bSucceeded;
	if (Record->PendingSaveParticipants.IsEmpty())
	{
		const bool bSaveSucceeded = Record->bSaveSucceeded;
		ClearLifecycleTimeout(UserKey);
		PlayerLifecycles.Remove(UserKey);
		OnServerPlayerOffline.Broadcast(UserId, bSaveSucceeded);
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

bool UServerSubsystem::Server_ReleaseTimedOutSaveLock(const FString& PlayerAccountId)
{
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client
		|| !RobotPlayerIdentity::IsValidServerPlayerId(PlayerAccountId))
	{
		return false;
	}
	FString UserKey;
	for (const TPair<FString, FRobotPlayerLifecycleRecord>& Pair : PlayerLifecycles)
	{
		if (Pair.Value.PlayerAccountId == PlayerAccountId)
		{
			UserKey = Pair.Key;
			break;
		}
	}
	const FRobotPlayerLifecycleRecord* Record = UserKey.IsEmpty() ? nullptr : PlayerLifecycles.Find(UserKey);
	if (!Record || Record->State != ERobotPlayerLifecycleState::SaveTimedOut)
	{
		return false;
	}
	if (USaveGameSubsystem::HasAnyPendingWritesForUser(GetGameInstance(), Record->UserId))
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝解除保存超时锁：该玩家仍有存档写入未结束。PlayerAccountId=%s"),
			*PlayerAccountId);
		return false;
	}
	UE_LOG(LogTemp, Warning, TEXT("运维显式解除保存超时登录锁；必须确认旧写入已停止。PlayerAccountId=%s"), *PlayerAccountId);
	const FUniqueNetIdRepl PlatformUserId = Record->UserId;
	USaveGameSubsystem::InvalidateCachedPlayerSaves(GetGameInstance(), PlatformUserId);
	PlayerLifecycles.Remove(UserKey);
	OnServerPlayerOffline.Broadcast(PlatformUserId, false);
	return true;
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

void UServerSubsystem::HandleLifecycleTimeout(const FString& UserKey)
{
	LifecycleTimeouts.Remove(UserKey);
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record)
	{
		return;
	}
	const FUniqueNetIdRepl UserId = Record->UserId;
	if (Record->State == ERobotPlayerLifecycleState::Loading)
	{
		TArray<FString> PendingNames;
		for (const FName Participant : Record->PendingLoadParticipants)
		{
			PendingNames.Add(Participant.ToString());
		}
		// 可玩性优先：存档门面自身的读失败已经会创建同类型新档；若某参与者仍未回调，
		// 不能永久阻断玩家。将生命周期放行并通过 bLoadSucceeded=false 告知上层禁用未就绪功能。
		UE_LOG(LogTemp, Error, TEXT("玩家存档参与者加载超时，已放行玩家并隔离迟到回调。UserId=%s Pending=%s"),
			*UserKey, *FString::Join(PendingNames, TEXT(",")));
		Record->PendingLoadParticipants.Empty();
		Record->bLoadSucceeded = false;
		if (Record->bQuitRequested)
		{
			// 玩家在加载期间已经掉线：超时只能结束加载等待，随后必须进入保存/下线流程。
			// 若仅改为 Ready，生命周期记录会永久占用该身份，导致后续重连被判定为重复登录。
			BeginSaving(UserKey);
			return;
		}
		Record->State = ERobotPlayerLifecycleState::Ready;
		OnServerPlayerReady.Broadcast(UserId, false);
		return;
	}
	if (Record->State == ERobotPlayerLifecycleState::Saving)
	{
		TArray<FString> PendingNames;
		for (const FName Participant : Record->PendingSaveParticipants)
		{
			PendingNames.Add(Participant.ToString());
		}
		// 可玩性优先：超时写入仍由存档协调层在后台重试，但玩家生命周期不能永久锁死。
		// 迟到的参与者回调会因旧记录已移除而被忽略；修订号和新档重建逻辑负责收敛磁盘状态。
		UE_LOG(LogTemp, Error,
			TEXT("玩家存档保存超时，已释放生命周期锁并保留后台写入。UserId=%s Pending=%s"),
			*UserKey, *FString::Join(PendingNames, TEXT(",")));
		OnServerSaveTimedOut.Broadcast(UserId);
		USaveGameSubsystem::InvalidateCachedPlayerSaves(GetGameInstance(), UserId);
		PlayerLifecycles.Remove(UserKey);
		OnServerPlayerOffline.Broadcast(UserId, false);
	}
}

void UServerSubsystem::FailPlayerLoading(const FString& UserKey, const FText& Reason)
{
	FRobotPlayerLifecycleRecord* Record = PlayerLifecycles.Find(UserKey);
	if (!Record || Record->State != ERobotPlayerLifecycleState::Loading)
	{
		return;
	}
	ClearLifecycleTimeout(UserKey);
	Record->bLoadSucceeded = false;
	Record->PendingLoadParticipants.Empty();
	Record->bQuitRequested = true;
	UE_LOG(LogTemp, Error, TEXT("%s UserId=%s"), *Reason.ToString(), *UserKey);
	BeginSaving(UserKey);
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
