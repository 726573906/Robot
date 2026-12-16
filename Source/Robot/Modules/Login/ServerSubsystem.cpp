// Fill out your copyright notice in the Description page of Project Settings.


#include "ServerSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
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
	Record.State = ERobotPlayerLifecycleState::Loading;
	Record.PendingLoadParticipants = SaveParticipants;
	ArmLifecycleTimeout(UserKey, LoadTimeoutSeconds);
	OnServerStartGame.Broadcast(UserId);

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
	if (!Record || Record->State != ERobotPlayerLifecycleState::Loading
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
	OnServerQuitGame.Broadcast(UserId);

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
	if (!Record || (Record->State != ERobotPlayerLifecycleState::Saving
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
	UE_LOG(LogTemp, Warning, TEXT("运维显式解除保存超时登录锁；必须确认旧写入已停止。PlayerAccountId=%s"), *PlayerAccountId);
	const FUniqueNetIdRepl PlatformUserId = Record->UserId;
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
		FailPlayerLoading(UserKey, FText::FromString(TEXT("玩家数据加载超时，请重新连接。")));
		return;
	}
	if (Record->State == ERobotPlayerLifecycleState::Saving)
	{
		TArray<FString> PendingNames;
		for (const FName Participant : Record->PendingSaveParticipants)
		{
			PendingNames.Add(Participant.ToString());
		}
		// 超时后保留记录会永久拒绝该账号登录，且没有任何 C++ 兜底解锁路径。
		// 直接结束此次离线流程并释放登录锁；迟到的参与者回调因记录不存在会被忽略。
		UE_LOG(LogTemp, Error,
			TEXT("玩家存档保存超时，已解除登录锁并结束离线流程。UserId=%s Pending=%s"),
			*UserKey, *FString::Join(PendingNames, TEXT(",")));
		OnServerSaveTimedOut.Broadcast(UserId);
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
