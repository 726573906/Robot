// Fill out your copyright notice in the Description page of Project Settings.

#include "SaveGameSubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"

#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/CriticalSection.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Interfaces/OnlineUserCloudInterface.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformMisc.h"
#include "Misc/SecureHash.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "TimerManager.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemTypes.h"
#include "SaveGameSetting.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Utility/FileUtils.h"

namespace
{
	constexpr uint32 RobotSaveMagic = 0x544F4252; // "RBOT"（小端）
	constexpr uint16 RobotSaveEnvelopeVersion = 3;
	constexpr int32 RobotMaximumSaveBytes = 64 * 1024 * 1024;
	constexpr int32 RobotLocalWriteRetryCount = 3;
	constexpr float RobotFailedSaveRetrySeconds = 5.0f;

	TSet<TWeakObjectPtr<USaveGameSubsystem>> RegisteredSaveSubsystems;

	const TCHAR* GetSaveScopeName(const ERobotSaveScope Scope)
	{
		switch (Scope)
		{
		case ERobotSaveScope::Player:
			return TEXT("Player");
		case ERobotSaveScope::World:
			return TEXT("World");
		default:
			return TEXT("Local");
		}
	}

	/** 线程池可调用的纯字节 envelope/checksum 判定，不创建 UObject。 */
	bool TryReadValidEnvelopeRevision(const TArray<uint8>& Data, int64& OutRevision)
	{
		OutRevision = 0;
		if (Data.IsEmpty() || Data.Num() > RobotMaximumSaveBytes)
		{
			return false;
		}
		FMemoryReader Reader(Data, true);
		uint32 Magic = 0;
		uint16 EnvelopeVersion = 0;
		uint16 Reserved = 0;
		int64 Revision = 0;
		int64 SavedAt = 0;
		int32 PayloadSize = 0;
		uint32 Checksum = 0;
		Reader << Magic;
		Reader << EnvelopeVersion;
		Reader << Reserved;
		Reader << Revision;
		Reader << SavedAt;
		Reader << PayloadSize;
		Reader << Checksum;
		if (Reader.IsError() || Magic != RobotSaveMagic || EnvelopeVersion != RobotSaveEnvelopeVersion
			|| Revision < 0 || SavedAt < 0 || PayloadSize <= 0
			|| static_cast<int64>(PayloadSize) != Reader.TotalSize() - Reader.Tell())
		{
			return false;
		}
		TArray<uint8> Payload;
		Payload.SetNumUninitialized(PayloadSize);
		Reader.Serialize(Payload.GetData(), PayloadSize);
		if (Reader.IsError() || Reader.Tell() != Reader.TotalSize()
			|| FCrc::MemCrc32(Payload.GetData(), Payload.Num()) != Checksum)
		{
			return false;
		}
		OutRevision = Revision;
		return true;
	}

	/**
	 * 完整落盘判定。Revision 只有在 envelope、checksum、UObject 反序列化和
	 * 业务 ValidateSaveData 全部成功后才有效。该函数只能在 GameThread 调用。
	 */
	bool TryReadFullyValidBaseRevision(const TArray<uint8>& Data, int64& OutRevision)
	{
		check(IsInGameThread());
		if (!TryReadValidEnvelopeRevision(Data, OutRevision))
		{
			return false;
		}
		FMemoryReader Reader(Data, true);
		uint32 Magic = 0;
		uint16 EnvelopeVersion = 0;
		uint16 Reserved = 0;
		int64 Revision = 0;
		int64 SavedAt = 0;
		int32 PayloadSize = 0;
		uint32 Checksum = 0;
		Reader << Magic;
		Reader << EnvelopeVersion;
		Reader << Reserved;
		Reader << Revision;
		Reader << SavedAt;
		Reader << PayloadSize;
		Reader << Checksum;
		TArray<uint8> Payload;
		Payload.SetNumUninitialized(PayloadSize);
		Reader.Serialize(Payload.GetData(), PayloadSize);
		UBaseSaveGame* SaveGame = Cast<UBaseSaveGame>(UGameplayStatics::LoadGameFromMemory(Payload));
		if (!SaveGame || SaveGame->SchemaVersion != UBaseSaveGame::CurrentSchemaVersion
			|| SaveGame->ContentVersion != UBaseSaveGame::CurrentContentVersion
			|| SaveGame->SaveRevision != Revision || SaveGame->SavedAtUnixSeconds != SavedAt
			|| SaveGame->CloudBaseRevision < 0 || SaveGame->CloudBaseRevision > Revision
			|| !SaveGame->ValidateSaveData())
		{
			return false;
		}
		OutRevision = Revision;
		return true;
	}
}

void USaveGameSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bIsDeinitializing = false;
	RegisteredSaveSubsystems.Add(this);
}

bool FRobotSaveId::IsValid() const
{
	return !OwnerKey.IsEmpty() && !SlotName.IsEmpty();
}

FString FRobotSaveId::ToCacheKey() const
{
	if (!IsValid())
	{
		return FString();
	}
	return FString::Printf(TEXT("%d:%d:%s:%d:%s"), static_cast<uint8>(Scope), OwnerKey.Len(), *OwnerKey,
		SlotName.Len(), *SlotName);
}

FString FRobotSaveId::ToDebugString() const
{
	const FString OwnerHash = OwnerKey.IsEmpty() ? TEXT("Invalid") : FMD5::HashAnsiString(*OwnerKey).Left(12);
	return FString::Printf(TEXT("Scope=%s OwnerHash=%s Slot=%s"), GetSaveScopeName(Scope), *OwnerHash, *SlotName);
}

void USaveGameSubsystem::Deinitialize()
{
	bIsDeinitializing = true;
	RegisteredSaveSubsystems.Remove(this);
	// 正常关服必须把防抖窗口中的最新运行态同步落盘，不能简单清除定时器。
	TSet<FString> ShutdownFlushedKeys;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : DebouncedSaveUsers)
	{
		UBaseSaveGame* SaveGame = AllSaveGames.FindRef(Pair.Key);
		if (!IsValid(SaveGame) || RevisionConflictedSaveKeys.Contains(Pair.Key)
			|| IdentityConflictedSaveKeys.Contains(Pair.Key))
		{
			continue;
		}
		const int64 ExpectedBaseRevision = SaveGame->SaveRevision;
		TArray<uint8> Data;
		if (!BuildSaveData(SaveGame, Data))
		{
			continue;
		}
		bool bRevisionConflict = false;
		const FString SlotName = GetSlotName();
		if (WriteLocalDataToPath(GetSavePath(SlotName, Pair.Value), GetBackupSavePath(SlotName, Pair.Value),
			Data, ExpectedBaseRevision, true, bRevisionConflict))
		{
			ShutdownFlushedKeys.Add(Pair.Key);
			if (ShouldUseCloudForUser(Pair.Value))
			{
				PersistOfflineCloudWrite(Pair.Value, SlotName, Data);
			}
		}
	}
	// 若异步队列仍在运行，以队列中最后一个快照作为关服落盘候选。系统级文件锁和
	// 修订号检查会保证它不会覆盖上面已经写入的更新防抖快照。
	for (TPair<FString, FRobotPendingLocalWrites>& Pair : PendingLocalWrites)
	{
		if (Pair.Value.Requests.IsEmpty() || ShutdownFlushedKeys.Contains(Pair.Key))
		{
			continue;
		}
		const FRobotLocalWriteRequest& Latest = Pair.Value.Requests.Last();
		bool bRevisionConflict = false;
		if (WriteLocalDataToPath(GetSavePath(Latest.SlotName, Latest.UserId),
			GetBackupSavePath(Latest.SlotName, Latest.UserId), Latest.Data,
			Latest.ExpectedBaseRevision, true, bRevisionConflict))
		{
			ShutdownFlushedKeys.Add(Pair.Key);
			if (ShouldUseCloudForUser(Latest.UserId))
			{
				PersistOfflineCloudWrite(Latest.UserId, Latest.SlotName, Latest.Data);
			}
		}
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(OfflineCloudRetryTimer);
		for (TPair<FString, FTimerHandle>& Pair : DebouncedSaveTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
		for (TPair<FString, FTimerHandle>& Pair : CloudReadTimeoutTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
		for (TPair<FString, FTimerHandle>& Pair : CloudWriteTimeoutTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
		for (TPair<FString, FTimerHandle>& Pair : CloudReconciliationTimeoutTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
		for (TPair<FString, FTimerHandle>& Pair : CloudReconciliationRetryTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
	}
	DebouncedSaveTimers.Empty();
	DebouncedSaveUsers.Empty();
	CloudReadTimeoutTimers.Empty();
	TimedOutCloudReadKeys.Empty();
	CloudWriteTimeoutTimers.Empty();
	CloudReconciliationTimeoutTimers.Empty();
	CloudReconciliationRetryTimers.Empty();
	// 关闭时落盘的可能只是事务中间日志，不能把它报告成业务成功并在析构期间继续副作用。
	TArray<FRobotLocalWriteCallback> LocalWriteCallbacks;
	for (TPair<FString, FRobotPendingLocalWrites>& Pair : PendingLocalWrites)
	{
		for (FRobotLocalWriteRequest& Request : Pair.Value.Requests)
		{
			if (Request.Completion)
			{
				LocalWriteCallbacks.Add(MoveTemp(Request.Completion));
			}
		}
	}
	PendingLocalWrites.Empty();
	OfflineCloudWrites.Empty();
	PendingStartupCloudData.Empty();
	UnreconciledCloudWriteKeys.Empty();
	PendingCloudReconciliationReads.Empty();
	AwaitingLateCloudReconciliationReads.Empty();
	PendingCloudConflictData.Empty();
	PendingSiblingConflictData.Empty();
	AuthorizedConflictResolutionWriteKeys.Empty();
	ActiveCloudReconciliationRequestIds.Empty();
	NextCloudRequestIds.Empty();
	PendingCloudEnumerationRequests.Empty();
	TimedOutCloudWriteKeys.Empty();
	RevisionConflictedSaveKeys.Empty();
	IdentityConflictedSaveKeys.Empty();
	RecreatedStorageKeys.Empty();
	DirtySaveKeys.Empty();
	RetiredSaveObjects.Empty();
	ClearCloudDelegates();
	TArray<FRobotLoadSaveCallback> PendingLoadCallbacks;
	for (TPair<FString, TArray<FRobotLoadSaveCallback>>& Pair : LoadHandlers)
	{
		for (FRobotLoadSaveCallback& Callback : Pair.Value)
		{
			if (Callback) PendingLoadCallbacks.Add(MoveTemp(Callback));
		}
	}
	TArray<FRobotLoadSaveDetailedCallback> PendingDetailedLoadCallbacks;
	for (TPair<FString, TArray<FRobotLoadSaveDetailedCallback>>& Pair : DetailedLoadHandlers)
	{
		for (FRobotLoadSaveDetailedCallback& Callback : Pair.Value)
		{
			if (Callback) PendingDetailedLoadCallbacks.Add(MoveTemp(Callback));
		}
	}
	TArray<FRobotWriteSaveCallback> PendingCloudCallbacks;
	for (TPair<FString, FRobotPendingCloudWrite>& Pair : PendingCloudWrites)
	{
		for (FRobotWriteSaveCallback& Callback : Pair.Value.ActiveCallbacks)
		{
			if (Callback) PendingCloudCallbacks.Add(MoveTemp(Callback));
		}
		for (FRobotWriteSaveCallback& Callback : Pair.Value.QueuedCallbacks)
		{
			if (Callback) PendingCloudCallbacks.Add(MoveTemp(Callback));
		}
	}
	LoadHandlers.Empty();
	DetailedLoadHandlers.Empty();
	ActiveLoadKeys.Empty();
	PendingCloudWrites.Empty();
	for (FRobotLocalWriteCallback& Callback : LocalWriteCallbacks)
	{
		Callback(false, false);
	}
	for (FRobotLoadSaveCallback& Callback : PendingLoadCallbacks)
	{
		Callback(false, nullptr);
	}
	for (FRobotLoadSaveDetailedCallback& Callback : PendingDetailedLoadCallbacks)
	{
		Callback(false, false, nullptr);
	}
	for (FRobotWriteSaveCallback& Callback : PendingCloudCallbacks)
	{
		Callback(false);
	}
	AllSaveGames.Empty();
	Super::Deinitialize();
}

bool USaveGameSubsystem::ValidateAllLoadedPlayerIdentities(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId, const FString& ExpectedPlayerAccountId)
{
	if (!GameInstance || !UserId.IsValid()
		|| !RobotPlayerIdentity::IsValidServerPlayerId(ExpectedPlayerAccountId))
	{
		return false;
	}
	bool bValid = true;
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem)
		{
			It.RemoveCurrent();
			continue;
		}
		if (Subsystem->GetGameInstance() == GameInstance)
		{
			bValid &= Subsystem->ValidateLoadedPlayerIdentity(UserId, ExpectedPlayerAccountId);
		}
	}
	return bValid;
}

bool USaveGameSubsystem::HasAnyPendingWritesForUser(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId)
{
	if (!GameInstance || !UserId.IsValid())
	{
		return false;
	}
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem)
		{
			It.RemoveCurrent();
			continue;
		}
		if (Subsystem->GetGameInstance() == GameInstance && Subsystem->HasPendingWritesForUser(UserId))
		{
			return true;
		}
	}
	return false;
}

void USaveGameSubsystem::InvalidateCachedPlayerSaves(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId)
{
	if (!GameInstance || !UserId.IsValid())
	{
		return;
	}
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem)
		{
			It.RemoveCurrent();
			continue;
		}
		if (Subsystem->GetGameInstance() != GameInstance)
		{
			continue;
		}
		const FRobotSaveId SaveId = Subsystem->ResolveSaveId(UserId);
		if (SaveId.IsValid() && SaveId.Scope == ERobotSaveScope::Player)
		{
			const FString Key = SaveId.ToCacheKey();
			if (UBaseSaveGame* Existing = Subsystem->AllSaveGames.FindRef(Key))
			{
				Subsystem->RetiredSaveObjects.Add(Existing);
			}
			Subsystem->AllSaveGames.Remove(Key);
			Subsystem->RevisionConflictedSaveKeys.Remove(Key);
			Subsystem->IdentityConflictedSaveKeys.Remove(Key);
		}
	}
}

void USaveGameSubsystem::Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveCallback Callback)
{
	if (!Callback)
	{
		Server_LoadSaveGame(UserId, FRobotLoadSaveDetailedCallback());
		return;
	}
	Server_LoadSaveGame(UserId, [Callback](const bool bWasSuccessful, const bool, UBaseSaveGame* InSaveGame)
	{
		Callback(bWasSuccessful, InSaveGame);
	});
}

void USaveGameSubsystem::Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveDetailedCallback Callback)
{
	Callback = GuardLoadCallback(UserId, MoveTemp(Callback));
	const FString SlotName = GetSlotName();
	const FRobotSaveId SaveId = ResolveSaveId(UserId, SlotName);
	if (!SaveId.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝加载无效存档 ID：%s"), *SaveId.ToDebugString());
		if (Callback)
		{
			Callback(false, false, nullptr);
		}
		return;
	}
	const FString Key = SaveId.ToCacheKey();
	// 先恢复跨重启状态机节点。ConflictPending 的主分支只在本地没有有效候选时
	// 重新物化；败方分支留在 PendingCloudConflictData，未显式选择前禁止上传。
	FRobotCloudSyncSnapshot PersistedSyncState;
	if (LoadCloudSyncState(UserId, SlotName, PersistedSyncState))
	{
		if (PersistedSyncState.State == ESaveCloudSyncState::ConflictPending
			&& !PersistedSyncState.Data.IsEmpty() && !PersistedSyncState.SecondaryData.IsEmpty())
		{
			const FRobotSaveCandidate PrimaryCandidate = AssessSaveData(PersistedSyncState.Data);
			const FRobotSaveCandidate SecondaryCandidate = AssessSaveData(PersistedSyncState.SecondaryData);
			if (PrimaryCandidate.IsValid() && SecondaryCandidate.IsValid())
			{
				PendingCloudConflictData.Add(Key, PersistedSyncState.SecondaryData);
				PendingSiblingConflictData.Add(Key, PersistedSyncState.SecondaryData);
				RevisionConflictedSaveKeys.Add(Key);
				if (!LoadLocalCandidate(UserId, SlotName).IsValid())
				{
					SaveLocalData(UserId, SlotName, PersistedSyncState.Data);
				}
			}
		}
		else if (!PersistedSyncState.Data.IsEmpty()
			&& PersistedSyncState.State != ESaveCloudSyncState::Idle
			&& PersistedSyncState.State != ESaveCloudSyncState::ConflictPending)
		{
			const FRobotSaveCandidate PendingCandidate = AssessSaveData(PersistedSyncState.Data);
			if (PendingCandidate.IsValid())
			{
				FRobotOfflineCloudWrite& PendingWrite = OfflineCloudWrites.FindOrAdd(Key);
				PendingWrite.UserId = UserId;
				PendingWrite.SlotName = SlotName;
				PendingWrite.Data = PersistedSyncState.Data;
				PendingWrite.State = PersistedSyncState.State == ESaveCloudSyncState::Uploading
					? ESaveCloudSyncState::Reconciling : PersistedSyncState.State;
				PendingWrite.LastReadOutcome = PersistedSyncState.LastReadOutcome;
				PendingWrite.RequestId = PersistedSyncState.RequestId;
				PendingWrite.RetryCount = PersistedSyncState.RetryCount;
				PendingWrite.NextRetryUnixSeconds = PersistedSyncState.NextRetryUnixSeconds;
				PendingStartupCloudData.Add(Key, PersistedSyncState.Data);
				UnreconciledCloudWriteKeys.Add(Key);
				NextCloudRequestIds.Add(Key, PersistedSyncState.RequestId);
			}
		}
	}
	if (RevisionConflictedSaveKeys.Contains(Key) && !PendingSiblingConflictData.Contains(Key))
	{
		RevisionConflictedSaveKeys.Remove(Key);
		// 版本冲突后缓存中的对象正是被拒绝写入的来源，必须真实重新读取磁盘/云。
		AllSaveGames.Remove(Key);
		UE_LOG(LogTemp, Warning, TEXT("重新加载版本冲突存档：%s"), *SaveId.ToDebugString());
	}
	else if (UBaseSaveGame* CachedSave = AllSaveGames.FindRef(Key))
	{
		if (Callback)
		{
			Callback(true, false, CachedSave);
		}
		return;
	}

	const bool bLoadAlreadyActive = ActiveLoadKeys.Contains(Key);
	TArray<FRobotLoadSaveDetailedCallback>& Callbacks = DetailedLoadHandlers.FindOrAdd(Key);
	if (Callback)
	{
		Callbacks.Add(MoveTemp(Callback));
	}
	if (bLoadAlreadyActive)
	{
		return;
	}
	ActiveLoadKeys.Add(Key);
	if (PendingSiblingConflictData.Contains(Key))
	{
		// 本地同 revision 分歧尚未由用户显式选择时，禁止再引入云分支改变现场。
		// 运行时使用已持久化的主分支继续游戏，ConflictPending 状态保持不变。
		LoadLocalSave(UserId, SlotName, Key, nullptr, false);
		return;
	}

	TArray<uint8> PersistedCloudData;
	const FString PersistedCloudPath = GetOfflineCloudWritePath(SlotName, UserId);
	const bool bHasPersistedCloudWrite = IFileManager::Get().FileExists(*PersistedCloudPath)
		|| IFileManager::Get().FileExists(*(PersistedCloudPath + TEXT(".bak")))
		|| IFileManager::Get().FileExists(*(PersistedCloudPath + TEXT(".tmp")));
	if (LoadPersistedOfflineCloudWrite(UserId, SlotName, PersistedCloudData))
	{
		// 待上传日志是本地权威分支，但不是“可以盲目覆盖云端”的许可。
		// 先与 main/bak/tmp 合并出本地最新候选，然后仍走正常云读取和三方比较。
		FRobotSaveCandidate PendingCandidate = ParseSaveData(PersistedCloudData);
		const FRobotSaveCandidate LocalCandidate = LoadLocalCandidate(UserId, SlotName);
		if (LocalCandidate.bValid && IsCandidateNewer(LocalCandidate, PendingCandidate))
		{
			PersistedCloudData = LocalCandidate.SerializedData;
		}
		if (!PersistedCloudData.IsEmpty())
		{
			FRobotOfflineCloudWrite& PendingWrite = OfflineCloudWrites.FindOrAdd(Key);
			PendingWrite.UserId = UserId;
			PendingWrite.SlotName = SlotName;
			PendingWrite.Data = PersistedCloudData;
			FRobotCloudSyncSnapshot PersistedState;
			if (LoadCloudSyncState(UserId, SlotName, PersistedState))
			{
				PendingWrite.State = PersistedState.State;
				PendingWrite.LastReadOutcome = PersistedState.LastReadOutcome;
				PendingWrite.RequestId = PersistedState.RequestId;
				PendingWrite.RetryCount = PersistedState.RetryCount;
				PendingWrite.NextRetryUnixSeconds = PersistedState.NextRetryUnixSeconds;
				NextCloudRequestIds.Add(Key, PersistedState.RequestId);
				if (PersistedState.State == ESaveCloudSyncState::ConflictPending
					&& !PersistedState.SecondaryData.IsEmpty())
				{
					PendingCloudConflictData.Add(Key, PersistedState.SecondaryData);
				}
			}
			else
			{
				PendingWrite.State = ESaveCloudSyncState::Reconciling;
				FRobotCloudSyncSnapshot InitialState;
				InitialState.State = ESaveCloudSyncState::Reconciling;
				InitialState.Data = PersistedCloudData;
				PersistCloudSyncState(UserId, SlotName, InitialState);
			}
			PendingStartupCloudData.Add(Key, PersistedCloudData);
			UnreconciledCloudWriteKeys.Add(Key);
			if (UWorld* World = GetWorld(); World
				&& !World->GetTimerManager().IsTimerActive(OfflineCloudRetryTimer))
			{
				World->GetTimerManager().SetTimer(OfflineCloudRetryTimer, this,
					&USaveGameSubsystem::FlushOfflineCloudWrites, 5.0f, true);
			}
		}
		// 不在这里 Flush：只有成功读取并比较云端分支后才能解除未协调状态。
	}
	else if (bHasPersistedCloudWrite)
	{
		// P0：cloudpending 损坏不能成为终止节点。先隔离所有坏兄弟，再从有效本地
		// 重建 pending 和显式 Reconciling 状态，然后继续正常云端读取。
		QuarantineFile(PersistedCloudPath, TEXT("cloudpending.corrupt"));
		QuarantineFile(PersistedCloudPath + TEXT(".bak"), TEXT("cloudpending.corrupt"));
		QuarantineFile(PersistedCloudPath + TEXT(".tmp"), TEXT("cloudpending.corrupt"));
		const FRobotSaveCandidate LocalCandidate = LoadLocalCandidate(UserId, SlotName);
		if (LocalCandidate.IsValid())
		{
			FRobotOfflineCloudWrite& PendingWrite = OfflineCloudWrites.FindOrAdd(Key);
			PendingWrite.UserId = UserId;
			PendingWrite.SlotName = SlotName;
			PendingWrite.Data = LocalCandidate.SerializedData;
			PendingWrite.State = ESaveCloudSyncState::Reconciling;
			PendingStartupCloudData.Add(Key, LocalCandidate.SerializedData);
			UnreconciledCloudWriteKeys.Add(Key);
			PersistOfflineCloudWrite(UserId, SlotName, LocalCandidate.SerializedData);
			FRobotCloudSyncSnapshot RebuiltState;
			RebuiltState.State = ESaveCloudSyncState::Reconciling;
			RebuiltState.Data = LocalCandidate.SerializedData;
			PersistCloudSyncState(UserId, SlotName, RebuiltState);
		}
		UE_LOG(LogTemp, Error, TEXT("云上传日志损坏，已隔离并继续云端协调：%s"), *Key);
	}

	if (CanUseCloudForUser(UserId) && !TimedOutCloudReadKeys.Contains(Key))
	{
		// 云端和本地都读取后按修订号决策；云读取超时的槽位在旧回调到达前只读本地。
		EnsureCloudDelegates();
		const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
		if (UserCloud.IsValid() && OnLoadGameCompleteDelegateHandle.IsValid() && UserCloud->ReadUserFile(*UserId, SlotName))
		{
			if (UWorld* World = GetWorld())
			{
				const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
				FTimerHandle& TimeoutHandle = CloudReadTimeoutTimers.FindOrAdd(Key);
				World->GetTimerManager().SetTimer(TimeoutHandle, FTimerDelegate::CreateLambda(
					[WeakThis, UserId, SlotName, Key]()
					{
						USaveGameSubsystem* Subsystem = WeakThis.Get();
						if (!Subsystem || !Subsystem->DetailedLoadHandlers.Contains(Key))
						{
							return;
						}
						Subsystem->CloudReadTimeoutTimers.Remove(Key);
						Subsystem->TimedOutCloudReadKeys.Add(Key);
						UE_LOG(LogTemp, Warning, TEXT("云存档读取超时，回退本地存档：%s"), *Key);
						Subsystem->LoadLocalSave(UserId, SlotName, Key);
					}), FMath::Max(5.0f, USaveGameSetting::Get()->CloudOperationTimeoutSeconds), false);
				return;
			}
			// 没有可用 World 时无法安装超时定时器，不能把加载请求永久留在活动集合中。
			// 将当前云请求隔离并立即回退本地；迟到回调只负责解除隔离。
			TimedOutCloudReadKeys.Add(Key);
			UE_LOG(LogTemp, Warning, TEXT("云存档读取无法安装超时定时器，立即回退本地：%s"), *Key);
			LoadLocalSave(UserId, SlotName, Key);
			return;
		}
	}
	LoadLocalSave(UserId, SlotName, Key);
}

void USaveGameSubsystem::OnLoadGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName)
{
	const FUniqueNetIdRepl UserIdRepl = UserId;
	const FString Key = GetUserIdSlotName(FileName, UserIdRepl);
	if (PendingCloudReconciliationReads.Remove(Key) > 0)
	{
		const uint64 RequestId = ActiveCloudReconciliationRequestIds.FindRef(Key);
		ActiveCloudReconciliationRequestIds.Remove(Key);
		if (UWorld* World = GetWorld())
		{
			if (FTimerHandle* Handle = CloudReconciliationTimeoutTimers.Find(Key))
			{
				World->GetTimerManager().ClearTimer(*Handle);
			}
		}
		CloudReconciliationTimeoutTimers.Remove(Key);
		FRobotSaveCandidate ReconciliationCloud;
		bool bReadAndCopied = false;
		if (bWasSuccessful)
		{
			const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
			TArray<uint8> FileData;
			if (UserCloud.IsValid() && UserCloud->GetFileContents(UserId, FileName, FileData))
			{
				ReconciliationCloud = ParseSaveData(FileData);
				UserCloud->ClearFile(UserId, FileName);
				bReadAndCopied = true;
			}
		}
		const ECloudReadOutcome ReadOutcome = ClassifyCloudRead(UserId, FileName, bWasSuccessful, bReadAndCopied);
		HandleCloudReconciliation(Key, UserIdRepl, FileName, ReadOutcome, ReconciliationCloud, RequestId);
		return;
	}
	if (AwaitingLateCloudReconciliationReads.Remove(Key) > 0)
	{
		// 当前 OSS 回调没有平台 RequestId，因此同进程超时后不重发同槽请求；
		// 迟到回调到达后才解除隔离，避免旧回调串到新请求。
		UE_LOG(LogTemp, Warning, TEXT("云协调超时请求迟到回调已消费，解除同槽隔离：%s"), *Key);
		FlushOfflineCloudWrites();
		return;
	}
	// 云接口没有平台请求 ID。没有活动协调请求时，回调只能被视为迟到回调，
	// 绝不能串到普通加载流程；状态机重启后会根据持久化 RequestId 重新协调。
	if (ActiveCloudReconciliationRequestIds.Contains(Key))
	{
		return;
	}
	if (TimedOutCloudReadKeys.Remove(Key) > 0)
	{
		// 超时请求没有请求序号，迟到回调只能用于解除隔离，不能交给后续同槽加载。
		UE_LOG(LogTemp, Warning, TEXT("忽略云存档读取超时后的迟到回调：%s"), *Key);
		return;
	}
	if (!DetailedLoadHandlers.Contains(Key))
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		if (FTimerHandle* TimeoutHandle = CloudReadTimeoutTimers.Find(Key))
		{
			World->GetTimerManager().ClearTimer(*TimeoutHandle);
		}
	}
	CloudReadTimeoutTimers.Remove(Key);

	FRobotSaveCandidate CloudCandidate;
	if (bWasSuccessful)
	{
		const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
		TArray<uint8> FileData;
		if (UserCloud.IsValid() && UserCloud->GetFileContents(UserId, FileName, FileData))
		{
			CloudCandidate = ParseSaveData(FileData);
			UserCloud->ClearFile(UserId, FileName);
		}
	}

	LoadLocalSave(UserIdRepl, FileName, Key, &CloudCandidate, bWasSuccessful);
}

void USaveGameSubsystem::OnEnumerateCloudFilesComplete(const bool bWasSuccessful,
	const FUniqueNetId& UserId)
{
	const FUniqueNetIdRepl UserIdRepl = UserId;
	const FString UserRequestKey = UserIdRepl.ToString();
	TArray<FRobotCloudEnumerationRequest> Requests;
	PendingCloudEnumerationRequests.RemoveAndCopyValue(UserRequestKey, Requests);
	const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
	if (!UserCloud.IsValid())
	{
		return;
	}
	TArray<FCloudFileHeader> Files;
	UserCloud->GetUserFileList(UserId, Files);
	for (const FRobotCloudEnumerationRequest& Request : Requests)
	{
		if (!PendingCloudReconciliationReads.Contains(Request.Key)
			|| ActiveCloudReconciliationRequestIds.FindRef(Request.Key) != Request.RequestId)
		{
			continue;
		}
		const bool bListed = bWasSuccessful && Files.ContainsByPredicate(
			[&Request](const FCloudFileHeader& Header)
			{
				return Header.FileName == Request.SlotName;
			});
		if (!bWasSuccessful || !bListed)
		{
			PendingCloudReconciliationReads.Remove(Request.Key);
			ActiveCloudReconciliationRequestIds.Remove(Request.Key);
			if (UWorld* World = GetWorld())
			{
				if (FTimerHandle* Handle = CloudReconciliationTimeoutTimers.Find(Request.Key))
				{
					World->GetTimerManager().ClearTimer(*Handle);
				}
			}
			CloudReconciliationTimeoutTimers.Remove(Request.Key);
			HandleCloudReconciliation(Request.Key, Request.UserId, Request.SlotName,
				bWasSuccessful ? ECloudReadOutcome::NotFound : ECloudReadOutcome::NetworkFailure,
				FRobotSaveCandidate(), Request.RequestId);
			continue;
		}
		if (!UserCloud->ReadUserFile(*Request.UserId, Request.SlotName))
		{
			PendingCloudReconciliationReads.Remove(Request.Key);
			ActiveCloudReconciliationRequestIds.Remove(Request.Key);
			if (UWorld* World = GetWorld())
			{
				if (FTimerHandle* Handle = CloudReconciliationTimeoutTimers.Find(Request.Key))
				{
					World->GetTimerManager().ClearTimer(*Handle);
				}
			}
			CloudReconciliationTimeoutTimers.Remove(Request.Key);
			HandleCloudReconciliation(Request.Key, Request.UserId, Request.SlotName,
				ECloudReadOutcome::NetworkFailure, FRobotSaveCandidate(), Request.RequestId);
		}
	}
}

void USaveGameSubsystem::LoadLocalSave(const FUniqueNetIdRepl& UserId, const FString& SlotName, const FString& Key,
	const FRobotSaveCandidate* CloudCandidate, const bool bCloudFileFound)
{
	const FRobotSaveCandidate DiskLocalCandidate = LoadLocalCandidate(UserId, SlotName);
	FRobotSaveCandidate LocalCandidate = DiskLocalCandidate;
	const bool bHasStartupPending = PendingStartupCloudData.Contains(Key);
	bool bPendingNeedsMaterialization = false;
	bool bLocalPendingConflict = false;
	if (const TArray<uint8>* PendingData = PendingStartupCloudData.Find(Key))
	{
		FRobotSaveCandidate PendingCandidate = ParseSaveData(*PendingData);
		if (PendingCandidate.bValid && IsExpectedSaveClass(PendingCandidate.SaveGame))
		{
			if (!LocalCandidate.bValid || IsCandidateNewer(PendingCandidate, LocalCandidate))
			{
				bPendingNeedsMaterialization = !DiskLocalCandidate.bValid
					|| DiskLocalCandidate.SerializedData != PendingCandidate.SerializedData;
				LocalCandidate = MoveTemp(PendingCandidate);
			}
			else if (PendingCandidate.Revision == LocalCandidate.Revision
				&& !RobotSavePersistenceRules::AreBranchesIdentical(
					PendingCandidate.SerializedData, LocalCandidate.SerializedData))
			{
				const FString ConflictId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
				PendingCloudConflictData.Add(Key, PendingCandidate.SerializedData);
				PendingSiblingConflictData.Add(Key, PendingCandidate.SerializedData);
				RevisionConflictedSaveKeys.Add(Key);
				bLocalPendingConflict = true;
				FRobotCloudSyncSnapshot ConflictState;
				ConflictState.State = ESaveCloudSyncState::ConflictPending;
				ConflictState.Data = LocalCandidate.SerializedData;
				ConflictState.SecondaryData = PendingCandidate.SerializedData;
				const bool bStatePersisted = PersistCloudSyncState(UserId, SlotName, ConflictState);
				const bool bLocalArchived = bStatePersisted && ArchiveConflictBranch(
					GetSavePath(SlotName, UserId), LocalCandidate.SerializedData, ConflictId);
				const bool bPendingArchived = bStatePersisted && ArchiveConflictBranch(
					GetOfflineCloudWritePath(SlotName, UserId), PendingCandidate.SerializedData, ConflictId);
				UE_LOG(LogTemp, Error,
					TEXT("本地与待上传日志同 revision 分歧，状态=%s 归档=%s：%s"),
					bStatePersisted ? TEXT("已落盘") : TEXT("仅内存"),
					bLocalArchived && bPendingArchived ? TEXT("完成") : TEXT("保留原位"), *Key);
			}
		}
	}
	if (bLocalPendingConflict && LocalCandidate.IsValid())
	{
		FinishLoad(Key, true, false, LocalCandidate.SaveGame);
		return;
	}
	const FRobotSaveCandidate* SelectedCandidate = nullptr;
	const bool bHasValidCloud = CloudCandidate && CloudCandidate->bValid
		&& IsExpectedSaveClass(CloudCandidate->SaveGame);
	const bool bCloudMatchesLocal = bHasValidCloud && LocalCandidate.bValid
		&& CloudCandidate->Revision == LocalCandidate.Revision
		&& CloudCandidate->SerializedData == LocalCandidate.SerializedData;
	if (bCloudMatchesLocal)
	{
		// 两端内容和 revision 完全一致，说明该 revision 已成功同步；基线可在内存中安全前移。
		LocalCandidate.SaveGame->CloudBaseRevision = LocalCandidate.Revision;
	}
	const bool bBothSidesChangedFromSameBase = bHasValidCloud && LocalCandidate.bValid
		&& CloudCandidate->SaveGame->CloudBaseRevision == LocalCandidate.SaveGame->CloudBaseRevision
		&& CloudCandidate->Revision != CloudCandidate->SaveGame->CloudBaseRevision
		&& LocalCandidate.Revision != LocalCandidate.SaveGame->CloudBaseRevision;
	if (bHasValidCloud && LocalCandidate.bValid
		&& (bBothSidesChangedFromSameBase
			|| (CloudCandidate->Revision == LocalCandidate.Revision
				&& CloudCandidate->SerializedData != LocalCandidate.SerializedData)))
	{
		// 真冲突不自动选边：本机分支继续作为运行时工作副本，云分支保留等待玩家选择，
		// 并暂停该槽位云上传。这样不阻断游戏，也不会用空档或任一分支静默覆盖另一分支。
		const FString ConflictPath = GetSavePath(SlotName, UserId)
			+ TEXT(".cloudconflict-") + FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"))
			+ TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString ConflictId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const bool bArchiveSucceeded = ArchiveConflictBranch(ConflictPath,
			CloudCandidate->SerializedData, ConflictId);
		PendingCloudConflictData.Add(Key, CloudCandidate->SerializedData);
		FRobotCloudSyncSnapshot ConflictState;
		ConflictState.State = ESaveCloudSyncState::ConflictPending;
		ConflictState.Data = LocalCandidate.SerializedData;
		ConflictState.SecondaryData = CloudCandidate->SerializedData;
		PersistCloudSyncState(UserId, SlotName, ConflictState);
		if (bArchiveSucceeded)
		{
			PendingStartupCloudData.Remove(Key);
			UnreconciledCloudWriteKeys.Remove(Key);
		}
		else
		{
			UE_LOG(LogTemp, Error, TEXT("云冲突归档失败，保留原同步状态与内存分支：%s"), *Key);
		}
		UE_LOG(LogTemp, Error, TEXT("检测到本地/云端双向修改冲突，已暂停云同步并继续使用本机分支：%s"), *Key);
		NotifySaveRecovery(UserId, TEXT("Save.CloudConflict"),
			NSLOCTEXT("RobotPrompt", "SaveCloudConflict",
				"检测到本机和云端都有不同进度，当前继续使用本机并暂停云同步，请选择保留的版本。"));
		FinishLoad(Key, true, false, LocalCandidate.SaveGame);
		return;
	}
	if (bHasValidCloud && (!LocalCandidate.bValid || IsCandidateNewer(*CloudCandidate, LocalCandidate)))
	{
		UnreconciledCloudWriteKeys.Remove(Key);
		MaterializeCloudCandidate(UserId, SlotName, Key, CloudCandidate->SerializedData, bCloudFileFound);
		return;
	}
	else if (LocalCandidate.bValid)
	{
		SelectedCandidate = &LocalCandidate;
		// 只有拿到可校验的云候选才算完成比较；“读取失败/文件损坏”不能当成云端为空，
		// 否则会把本地待上传分支静默覆盖未知云数据。
		const bool bCloudComparisonCompleted = bHasValidCloud;
		const bool bShouldUpload = ShouldUseCloudForUser(UserId) && bCloudComparisonCompleted
			&& !bCloudMatchesLocal
			&& (bHasStartupPending || (bHasValidCloud && IsCandidateNewer(LocalCandidate, *CloudCandidate)));
		if (bPendingNeedsMaterialization)
		{
			MaterializePendingUploadCandidate(UserId, SlotName, Key, LocalCandidate.SerializedData,
				bCloudComparisonCompleted, bShouldUpload);
			return;
		}
		if (bHasStartupPending && bCloudComparisonCompleted)
		{
			PendingStartupCloudData.Remove(Key);
			UnreconciledCloudWriteKeys.Remove(Key);
			if (!bShouldUpload)
			{
				OfflineCloudWrites.Remove(Key);
				RemovePersistedOfflineCloudWrite(UserId, SlotName);
			}
		}
		if (bShouldUpload)
		{
			// 已完成三方比较且仅本地变化，才允许进入上传队列。
			CacheOfflineCloudWrite(UserId, SlotName, LocalCandidate.SerializedData);
			if (CanUseCloudForUser(UserId)) FlushOfflineCloudWrites();
		}
	}
	const bool bLocalFileFound = IFileManager::Get().FileExists(*GetSavePath(SlotName, UserId))
		|| IFileManager::Get().FileExists(*GetBackupSavePath(SlotName, UserId))
		|| IFileManager::Get().FileExists(*(GetSavePath(SlotName, UserId) + TEXT(".tmp")));
	const bool bSaveNotFound = !bLocalFileFound && !bCloudFileFound && !bHasStartupPending;
	if (SelectedCandidate)
	{
		const bool bSelectedCloudOnly = SelectedCandidate == CloudCandidate;
		FinishLoad(Key, true, bSaveNotFound, SelectedCandidate->SaveGame);
		if (bSelectedCloudOnly)
		{
			ScheduleDeferredSave(UserId, Key, 1.0f);
		}
		return;
	}

	// 无论是损坏、类型错误、读盘失败还是明确不存在，都建立同类型新档继续游戏。
	// 只要旧文件存在就先归档；首次运行不提示。
	UBaseSaveGame* FreshSave = CreateFreshSave(UserId, SlotName, Key, bLocalFileFound,
		!bSaveNotFound, bSaveNotFound ? TEXT("NotFound") : TEXT("LoadFailed"));
	FinishLoad(Key, FreshSave != nullptr, bSaveNotFound, FreshSave);
}

void USaveGameSubsystem::MaterializeCloudCandidate(const FUniqueNetIdRepl& UserId, const FString& SlotName,
	const FString& Key, const TArray<uint8>& CloudData, const bool bCloudFileFound)
{
	if (!PreflightLocalWrite(UserId, SlotName, CloudData))
	{
		TArray<uint8> FailedData = CloudData;
		FinishCloudMaterialization(UserId, SlotName, Key, MoveTemp(FailedData), bCloudFileFound, false);
		return;
	}
	const FString Path = GetSavePath(SlotName, UserId);
	const FString BackupPath = GetBackupSavePath(SlotName, UserId);
	TArray<uint8> DataCopy = CloudData;
	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, UserId, SlotName, Key, Path, BackupPath, Data = MoveTemp(DataCopy), bCloudFileFound]() mutable
		{
			bool bRevisionConflict = false;
			const bool bWriteSucceeded = WriteLocalDataToPath(
				Path, BackupPath, Data, 0, false, bRevisionConflict, 0.25f);
			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, UserId, SlotName, Key, Data = MoveTemp(Data), bCloudFileFound, bWriteSucceeded]() mutable
				{
					if (USaveGameSubsystem* Subsystem = WeakThis.Get())
					{
						Subsystem->FinishCloudMaterialization(UserId, SlotName, Key, MoveTemp(Data),
							bCloudFileFound, bWriteSucceeded);
					}
				});
		});
}

void USaveGameSubsystem::FinishCloudMaterialization(const FUniqueNetIdRepl& UserId, const FString& SlotName,
	const FString& Key, TArray<uint8>&& CloudData, const bool bCloudFileFound, const bool bWriteSucceeded)
{
	if (!ActiveLoadKeys.Contains(Key))
	{
		return;
	}
	FRobotSaveCandidate LocalCandidate = LoadLocalCandidate(UserId, SlotName);
	if (bWriteSucceeded && LocalCandidate.bValid && LocalCandidate.SerializedData == CloudData)
	{
		PendingStartupCloudData.Remove(Key);
		UnreconciledCloudWriteKeys.Remove(Key);
		OfflineCloudWrites.Remove(Key);
		RemovePersistedOfflineCloudWrite(UserId, SlotName);
		FinishLoad(Key, true, false, LocalCandidate.SaveGame);
		return;
	}

	FRobotSaveCandidate CloudCandidate = ParseSaveData(CloudData);
	const bool bValidCloud = CloudCandidate.bValid && IsExpectedSaveClass(CloudCandidate.SaveGame);
	if (bValidCloud)
	{
		// 物化失败也不丢分支：云数据作为待重试日志和独立隔离副本保留。
		const FString IncomingPath = GetSavePath(SlotName, UserId)
			+ TEXT(".cloudincoming-") + FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"))
			+ TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		bool bArchiveIncomingRevision = false;
		WriteLocalDataToPath(IncomingPath, IncomingPath + TEXT(".bak"), CloudData,
			0, false, bArchiveIncomingRevision, 0.25f);
		CacheOfflineCloudWrite(UserId, SlotName, CloudData);
	}
	if (const TArray<uint8>* PendingData = PendingStartupCloudData.Find(Key))
	{
		FRobotSaveCandidate PendingCandidate = ParseSaveData(*PendingData);
		if (PendingCandidate.bValid && IsExpectedSaveClass(PendingCandidate.SaveGame)
			&& (!LocalCandidate.bValid || IsCandidateNewer(PendingCandidate, LocalCandidate)))
		{
			// 云档物化失败时，跨重启上传日志仍是本地权威分支，不能退回更旧 main。
			LocalCandidate = MoveTemp(PendingCandidate);
		}
	}

	if (LocalCandidate.bValid)
	{
		UE_LOG(LogTemp, Error, TEXT("云档更新版本无法落到本地，已继续使用有效本地档并保留云分支：%s"), *Key);
		NotifySaveRecovery(UserId, TEXT("Save.CloudDownloadDeferred"),
			NSLOCTEXT("RobotPrompt", "SaveCloudDownloadDeferred",
				"云端进度暂时无法写入本机，已继续使用本机存档并保留云端副本。"));
		FinishLoad(Key, true, false, LocalCandidate.SaveGame);
		return;
	}
	if (bValidCloud)
	{
		// 本地不存在但云副本可恢复时先进入游戏，后续延迟保存继续尝试落盘。
		FinishLoad(Key, true, false, CloudCandidate.SaveGame);
		ScheduleDeferredSave(UserId, Key, 1.0f);
		return;
	}

	const bool bLocalFileFound = IFileManager::Get().FileExists(*GetSavePath(SlotName, UserId))
		|| IFileManager::Get().FileExists(*GetBackupSavePath(SlotName, UserId))
		|| IFileManager::Get().FileExists(*(GetSavePath(SlotName, UserId) + TEXT(".tmp")));
	const bool bSaveNotFound = !bLocalFileFound && !bCloudFileFound;
	UBaseSaveGame* FreshSave = CreateFreshSave(UserId, SlotName, Key, bLocalFileFound,
		!bSaveNotFound, bSaveNotFound ? TEXT("NotFound") : TEXT("CloudMaterializationFailed"));
	FinishLoad(Key, FreshSave != nullptr, bSaveNotFound, FreshSave);
}

void USaveGameSubsystem::MaterializePendingUploadCandidate(const FUniqueNetIdRepl& UserId,
	const FString& SlotName, const FString& Key, const TArray<uint8>& Data,
	const bool bCloudReadSucceeded, const bool bUploadAfter)
{
	if (!PreflightLocalWrite(UserId, SlotName, Data))
	{
		TArray<uint8> FailedData = Data;
		FinishPendingUploadMaterialization(UserId, SlotName, Key, MoveTemp(FailedData),
			bCloudReadSucceeded, bUploadAfter, false);
		return;
	}
	const FString Path = GetSavePath(SlotName, UserId);
	const FString BackupPath = GetBackupSavePath(SlotName, UserId);
	TArray<uint8> DataCopy = Data;
	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	Async(EAsyncExecution::ThreadPool,
		[WeakThis, UserId, SlotName, Key, Path, BackupPath, Data = MoveTemp(DataCopy),
			bCloudReadSucceeded, bUploadAfter]() mutable
		{
			bool bRevisionConflict = false;
			const bool bWriteSucceeded = WriteLocalDataToPath(
				Path, BackupPath, Data, 0, false, bRevisionConflict, 0.25f);
			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, UserId, SlotName, Key, Data = MoveTemp(Data), bCloudReadSucceeded,
					bUploadAfter, bWriteSucceeded]() mutable
				{
					if (USaveGameSubsystem* Subsystem = WeakThis.Get())
					{
						Subsystem->FinishPendingUploadMaterialization(UserId, SlotName, Key, MoveTemp(Data),
							bCloudReadSucceeded, bUploadAfter, bWriteSucceeded);
					}
				});
		});
}

void USaveGameSubsystem::FinishPendingUploadMaterialization(const FUniqueNetIdRepl& UserId,
	const FString& SlotName, const FString& Key, TArray<uint8>&& Data,
	const bool bCloudReadSucceeded, const bool bUploadAfter, const bool bWriteSucceeded)
{
	if (!ActiveLoadKeys.Contains(Key))
	{
		return;
	}
	FRobotSaveCandidate Candidate = bWriteSucceeded ? LoadLocalCandidate(UserId, SlotName) : ParseSaveData(Data);
	if (!Candidate.bValid || !IsExpectedSaveClass(Candidate.SaveGame))
	{
		Candidate = ParseSaveData(Data);
	}
	if (!Candidate.bValid || !IsExpectedSaveClass(Candidate.SaveGame))
	{
		const bool bHasFiles = IFileManager::Get().FileExists(*GetSavePath(SlotName, UserId))
			|| IFileManager::Get().FileExists(*GetBackupSavePath(SlotName, UserId));
		UBaseSaveGame* FreshSave = CreateFreshSave(UserId, SlotName, Key, bHasFiles, true,
			TEXT("PendingUploadMaterializationFailed"));
		FinishLoad(Key, FreshSave != nullptr, false, FreshSave);
		return;
	}

	PendingStartupCloudData.Remove(Key);
	if (bCloudReadSucceeded)
	{
		UnreconciledCloudWriteKeys.Remove(Key);
		if (!bUploadAfter)
		{
			OfflineCloudWrites.Remove(Key);
			RemovePersistedOfflineCloudWrite(UserId, SlotName);
		}
	}
	FinishLoad(Key, true, false, Candidate.SaveGame);
	if (!bWriteSucceeded)
	{
		// 内存可继续使用完整待上传快照；本地权威文件由延迟保存继续重试。
		ScheduleDeferredSave(UserId, Key, 1.0f);
	}
	if (bUploadAfter && CanUseCloudForUser(UserId))
	{
		FlushOfflineCloudWrites();
	}
}

bool USaveGameSubsystem::BuildSaveData(UBaseSaveGame* SaveGame, TArray<uint8>& OutData,
	const bool bAdvanceRevision) const
{
	OutData.Reset();
	if (!IsExpectedSaveClass(SaveGame) || SaveGame->SchemaVersion != UBaseSaveGame::CurrentSchemaVersion
		|| SaveGame->ContentVersion != UBaseSaveGame::CurrentContentVersion
		|| SaveGame->SaveRevision == MAX_int64 || SaveGame->CloudBaseRevision < 0
		|| SaveGame->CloudBaseRevision > SaveGame->SaveRevision)
	{
		return false;
	}
	if (!SaveGame->ValidateSaveData())
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝保存未通过业务校验的数据：Class=%s"), *GetNameSafe(SaveGame->GetClass()));
		return false;
	}

	if (bAdvanceRevision)
	{
		++SaveGame->SaveRevision;
	}
	SaveGame->SavedAtUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
	SaveGame->LastWriterDeviceId = FPlatformMisc::GetDeviceId();
	TArray<uint8> Payload;
	if (!UGameplayStatics::SaveGameToMemory(SaveGame, Payload) || Payload.IsEmpty()
		|| Payload.Num() > RobotMaximumSaveBytes - 1024)
	{
		return false;
	}

	const uint32 Checksum = FCrc::MemCrc32(Payload.GetData(), Payload.Num());
	uint32 Magic = RobotSaveMagic;
	uint16 EnvelopeVersion = RobotSaveEnvelopeVersion;
	uint16 Reserved = 0;
	int64 Revision = SaveGame->SaveRevision;
	int64 SavedAt = SaveGame->SavedAtUnixSeconds;
	int32 PayloadSize = Payload.Num();
	FMemoryWriter Writer(OutData, true);
	Writer << Magic;
	Writer << EnvelopeVersion;
	Writer << Reserved;
	Writer << Revision;
	Writer << SavedAt;
	Writer << PayloadSize;
	uint32 MutableChecksum = Checksum;
	Writer << MutableChecksum;
	Writer.Serialize(Payload.GetData(), PayloadSize);
	return !Writer.IsError();
}

FRobotSaveCandidate USaveGameSubsystem::ParseSaveData(const TArray<uint8>& Data) const
{
	FRobotSaveCandidate Candidate;
	// 统一完整性判定：非空但无法通过任一层校验的数据一律是 Corrupt，
	// 不能因为头部看起来像新版本就参与版本比较。
	Candidate.Integrity = Data.IsEmpty() ? ESaveIntegrity::Missing : ESaveIntegrity::Corrupt;
	if (Data.IsEmpty() || Data.Num() > RobotMaximumSaveBytes)
	{
		return Candidate;
	}

	uint32 Magic = 0;
	if (Data.Num() >= static_cast<int32>(sizeof(Magic)))
	{
		FMemory::Memcpy(&Magic, Data.GetData(), sizeof(Magic));
	}
	if (Magic != RobotSaveMagic)
	{
		// 第三代封装不接受没有魔数/校验和的旧格式。
		return Candidate;
	}

	FMemoryReader Reader(Data, true);
	uint16 EnvelopeVersion = 0;
	uint16 Reserved = 0;
	int64 Revision = 0;
	int64 SavedAt = 0;
	int32 PayloadSize = 0;
	uint32 Checksum = 0;
	Reader << Magic;
	Reader << EnvelopeVersion;
	Reader << Reserved;
	Reader << Revision;
	Reader << SavedAt;
	Reader << PayloadSize;
	Reader << Checksum;
	if (Reader.IsError() || EnvelopeVersion != RobotSaveEnvelopeVersion || Revision < 0 || SavedAt < 0
		|| PayloadSize <= 0 || static_cast<int64>(PayloadSize) != Reader.TotalSize() - Reader.Tell())
	{
		return Candidate;
	}

	TArray<uint8> Payload;
	Payload.SetNumUninitialized(PayloadSize);
	Reader.Serialize(Payload.GetData(), PayloadSize);
	if (Reader.IsError() || FCrc::MemCrc32(Payload.GetData(), Payload.Num()) != Checksum)
	{
		return Candidate;
	}
	UBaseSaveGame* SaveGame = Cast<UBaseSaveGame>(UGameplayStatics::LoadGameFromMemory(Payload));
	if (!SaveGame || SaveGame->SchemaVersion != UBaseSaveGame::CurrentSchemaVersion
		|| SaveGame->ContentVersion != UBaseSaveGame::CurrentContentVersion
		|| SaveGame->SaveRevision != Revision
		|| SaveGame->SavedAtUnixSeconds != SavedAt || SaveGame->CloudBaseRevision > Revision)
	{
		return Candidate;
	}
	if (!MigrateAndValidateSave(SaveGame))
	{
		return Candidate;
	}

	Candidate.SaveGame = SaveGame;
	Candidate.SerializedData = Data;
	Candidate.Revision = Revision;
	Candidate.SavedAtUnixSeconds = SavedAt;
	Candidate.Integrity = ESaveIntegrity::Valid;
	Candidate.bValid = true;
	return Candidate;
}

FRobotSaveCandidate USaveGameSubsystem::AssessSaveData(const TArray<uint8>& Data) const
{
	// 所有调用方统一经过 ParseSaveData；这里保留具名入口，禁止后续新增代码
	// 直接读取 Magic/Revision 代替全文 checksum + 反序列化校验。
	return ParseSaveData(Data);
}

bool USaveGameSubsystem::MigrateAndValidateSave(UBaseSaveGame* SaveGame) const
{
	// 第三代存档明确不兼容旧数据；版本不完全一致时直接拒绝。
	if (!IsValid(SaveGame) || SaveGame->SchemaVersion != UBaseSaveGame::CurrentSchemaVersion)
	{
		return false;
	}
	return SaveGame->ValidateSaveData();
}

FRobotSaveCandidate USaveGameSubsystem::LoadLocalCandidate(const FUniqueNetIdRepl& UserId, const FString& SlotName)
{
	const FString MainPath = GetSavePath(SlotName, UserId);
	const TArray<FString> CandidatePaths{MainPath, GetBackupSavePath(SlotName, UserId), MainPath + TEXT(".tmp")};
	FRobotSaveCandidate BestCandidate;
	FString BestPath;
	const FString Key = GetUserIdSlotName(SlotName, UserId);
	for (const FString& CandidatePath : CandidatePaths)
	{
		TArray<uint8> FileData;
		if (!FFileHelper::LoadFileToArray(FileData, *CandidatePath))
		{
			if (IFileManager::Get().FileExists(*CandidatePath))
			{
				QuarantineFile(CandidatePath, TEXT("unreadable"));
			}
			continue;
		}
		FRobotSaveCandidate Candidate = AssessSaveData(FileData);
		if (!Candidate.IsValid() || !IsExpectedSaveClass(Candidate.SaveGame))
		{
			QuarantineFile(CandidatePath, TEXT("corrupt"));
			continue;
		}
		if (!BestCandidate.bValid || IsCandidateNewer(Candidate, BestCandidate))
		{
			BestCandidate = MoveTemp(Candidate);
			BestPath = CandidatePath;
		}
		else if (BestCandidate.Revision == Candidate.Revision
			&& !RobotSavePersistenceRules::AreBranchesIdentical(
				BestCandidate.SerializedData, Candidate.SerializedData))
		{
			// 两条分支本身都完整有效，但同 revision 不允许自动选边。
			// 先把每一支移入独立 conflicts/GUID 目录，再把状态写入磁盘；
			// 当前进程仍可使用 BestCandidate，但任何保存必须等待显式选择。
			const FString ConflictId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
			FRobotCloudSyncSnapshot ConflictSnapshot;
			ConflictSnapshot.State = ESaveCloudSyncState::ConflictPending;
			ConflictSnapshot.Data = BestCandidate.SerializedData;
			ConflictSnapshot.SecondaryData = Candidate.SerializedData;
			const bool bStatePersisted = PersistCloudSyncState(UserId, SlotName, ConflictSnapshot);
			bool bArchivedBest = false;
			bool bArchivedCandidate = false;
			if (bStatePersisted)
			{
				bArchivedBest = ArchiveConflictBranch(BestPath, BestCandidate.SerializedData, ConflictId);
				bArchivedCandidate = ArchiveConflictBranch(CandidatePath, Candidate.SerializedData, ConflictId);
			}
			BestCandidate.bHasConflictSibling = true;
			RevisionConflictedSaveKeys.Add(Key);
			PendingSiblingConflictData.Add(Key, Candidate.SerializedData);
			PendingCloudConflictData.Add(Key, Candidate.SerializedData);
			if (bStatePersisted)
			{
				NotifySaveRecovery(UserId, TEXT("Save.LocalSiblingConflict"),
					NSLOCTEXT("RobotPrompt", "SaveLocalSiblingConflict",
						"检测到两份完整本地存档版本号相同但内容不同，已分别保留，请选择要继续使用的分支。"));
			}
			UE_LOG(LogTemp, Error,
				TEXT("本地候选 revision 相同但内容不同，状态=%s 归档=%s，等待显式选择：%s"),
				bStatePersisted ? TEXT("已落盘") : TEXT("仅内存"),
				bArchivedBest && bArchivedCandidate ? TEXT("完成") : TEXT("保留原位"), *CandidatePath);
		}
	}
	return BestCandidate;
}

bool USaveGameSubsystem::PreflightLocalWrite(const FUniqueNetIdRepl& UserId,
	const FString& SlotName, const TArray<uint8>& Data)
{
	check(IsInGameThread());
	const FRobotSaveCandidate Incoming = AssessSaveData(Data);
	if (!Incoming.IsValid() || !IsExpectedSaveClass(Incoming.SaveGame))
	{
		return false;
	}
	// 全部 main/bak/tmp 在 GameThread 完成 ParseSaveData；损坏候选在这里隔离。
	// Worker 只复核不可变 envelope/checksum 和 Revision，绝不创建 UObject。
	LoadLocalCandidate(UserId, SlotName);
	return true;
}

FString USaveGameSubsystem::GetCloudSyncStatePath(const FString& SlotName,
	const FUniqueNetIdRepl& UserId) const
{
	return GetSavePath(SlotName, UserId) + TEXT(".cloudstate");
}

bool USaveGameSubsystem::PersistCloudSyncState(const FUniqueNetIdRepl& UserId,
	const FString& SlotName, const FRobotCloudSyncSnapshot& Snapshot) const
{
	FRobotCloudSyncSnapshot StateToWrite = Snapshot;
	FRobotCloudSyncSnapshot ExistingState;
	if (LoadCloudSyncState(UserId, SlotName, ExistingState))
	{
		StateToWrite.StateRevision = FMath::Max(StateToWrite.StateRevision,
			ExistingState.StateRevision + 1);
	}
	else if (StateToWrite.StateRevision == 0)
	{
		StateToWrite.StateRevision = 1;
	}
	TArray<uint8> SerializedState;
	if (!RobotSavePersistenceRules::SerializeSnapshot(StateToWrite, SerializedState))
	{
		UE_LOG(LogTemp, Error, TEXT("云同步状态序列化失败，保留内存状态：%s"),
			*GetUserIdSlotName(SlotName, UserId));
		return false;
	}
	const FString Path = GetCloudSyncStatePath(SlotName, UserId);
	if (!WriteAtomicBytesToPath(Path, Path + TEXT(".bak"), SerializedState, 0.25f))
	{
		UE_LOG(LogTemp, Error, TEXT("云同步状态落盘失败，保留内存状态：%s"),
			*GetUserIdSlotName(SlotName, UserId));
		return false;
	}
	return true;
}

bool USaveGameSubsystem::LoadCloudSyncState(const FUniqueNetIdRepl& UserId,
	const FString& SlotName, FRobotCloudSyncSnapshot& OutSnapshot) const
{
	OutSnapshot = FRobotCloudSyncSnapshot();
	const FString Path = GetCloudSyncStatePath(SlotName, UserId);
	const TArray<FString> CandidatePaths{Path, Path + TEXT(".bak"), Path + TEXT(".tmp")};
	bool bFoundValid = false;
	uint64 BestStateRevision = 0;
	for (const FString& CandidatePath : CandidatePaths)
	{
		TArray<uint8> Data;
		if (!FFileHelper::LoadFileToArray(Data, *CandidatePath))
		{
			continue;
		}
		FRobotCloudSyncSnapshot CandidateSnapshot;
		if (RobotSavePersistenceRules::DeserializeSnapshot(Data, CandidateSnapshot))
		{
			if (!bFoundValid || CandidateSnapshot.StateRevision > BestStateRevision)
			{
				OutSnapshot = MoveTemp(CandidateSnapshot);
				BestStateRevision = OutSnapshot.StateRevision;
				bFoundValid = true;
			}
			continue;
		}
		QuarantineFile(CandidatePath, TEXT("state-corrupt"));
	}
	return bFoundValid;
}

bool USaveGameSubsystem::RemoveCloudSyncState(const FUniqueNetIdRepl& UserId,
	const FString& SlotName) const
{
	const FString Path = GetCloudSyncStatePath(SlotName, UserId);
	IFileManager& FileManager = IFileManager::Get();
	bool bSucceeded = true;
	for (const FString& CandidatePath : {Path, Path + TEXT(".bak"), Path + TEXT(".tmp")})
	{
		if (FileManager.FileExists(*CandidatePath) && !FileManager.Delete(*CandidatePath, false, true, true))
		{
			UE_LOG(LogTemp, Error, TEXT("云同步状态清理失败，保留状态文件：%s"), *CandidatePath);
			bSucceeded = false;
		}
	}
	return bSucceeded;
}

bool USaveGameSubsystem::IsExpectedSaveClass(const UBaseSaveGame* SaveGame) const
{
	const TSubclassOf<UBaseSaveGame> ExpectedClass =
		const_cast<USaveGameSubsystem*>(this)->GetSaveGameClass();
	return IsValid(SaveGame) && ExpectedClass && SaveGame->IsA(ExpectedClass);
}

bool USaveGameSubsystem::IsCandidateNewer(const FRobotSaveCandidate& Candidate, const FRobotSaveCandidate& Other)
{
	// updatedAt 仅用于展示和排障；分支顺序只能由单调 revision 决定。
	return Candidate.Revision > Other.Revision;
}

UBaseSaveGame* USaveGameSubsystem::CreateFreshSave(const FUniqueNetIdRepl& UserId, const FString& SlotName,
	const FString& Key, const bool bArchiveExisting, const bool bNotifyPlayer, const TCHAR* Reason)
{
	if (UBaseSaveGame* Existing = AllSaveGames.FindRef(Key))
	{
		RetiredSaveObjects.Add(Existing);
	}
	if (bArchiveExisting)
	{
		QuarantineCorruptSave(UserId, SlotName);
	}
	UBaseSaveGame* FreshSave = NewObject<UBaseSaveGame>(this, GetSaveGameClass());
	if (!IsValid(FreshSave))
	{
		UE_LOG(LogTemp, Error, TEXT("无法创建替代存档：%s Reason=%s"), *Key, Reason ? Reason : TEXT("Unknown"));
		return nullptr;
	}
	if (UserId.IsValid())
	{
		if (const UServerSubsystem* Server = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
		{
			FreshSave->PlayerAccountId = Server->GetPlayerAccountId(UserId);
		}
	}
	AllSaveGames.Add(Key, FreshSave);
	RevisionConflictedSaveKeys.Remove(Key);
	IdentityConflictedSaveKeys.Remove(Key);
	RecreatedStorageKeys.Add(Key);
	DirtySaveKeys.Add(Key);
	UE_LOG(LogTemp, Warning, TEXT("存档不可用，已保留旧文件并创建同类型新档：%s Reason=%s"),
		*Key, Reason ? Reason : TEXT("Unknown"));
	if (bNotifyPlayer)
	{
		NotifySaveRecovery(UserId, TEXT("Save.Recreated"),
			NSLOCTEXT("RobotPrompt", "SaveRecreated",
				"存档读取异常，旧文件已保留并创建了新存档，当前游戏可以继续。"));
	}
	// 新档不能只停留在运行内存中。给业务加载回调留出初始化默认数据的时间后，
	// 将当前缓存中的最新对象写入；若业务期间主动保存，该定时器会被正常保存路径取消。
	ScheduleDeferredSave(UserId, Key, 0.5f);
	return FreshSave;
}

void USaveGameSubsystem::RecreateStorageAfterWriteFailure(const FString& Key,
	const FUniqueNetIdRepl& UserId, const FString& SlotName, const TCHAR* Reason)
{
	UBaseSaveGame* CurrentSave = AllSaveGames.FindRef(Key);
	if (!RecreatedStorageKeys.Contains(Key))
	{
		QuarantineCorruptSave(UserId, SlotName);
		RevisionConflictedSaveKeys.Remove(Key);
		IdentityConflictedSaveKeys.Remove(Key);
		RecreatedStorageKeys.Add(Key);
		DirtySaveKeys.Add(Key);
		UE_LOG(LogTemp, Error, TEXT("存档写入持续失败，已归档旧槽位并准备重建：%s Reason=%s"),
			*Key, Reason ? Reason : TEXT("Unknown"));
		NotifySaveRecovery(UserId, TEXT("Save.WriteRecovery"),
			NSLOCTEXT("RobotPrompt", "SaveWriteRecovery",
				"存档写入暂时失败，系统正在后台重建存档；当前游戏可以继续。"));
	}
	// 未成功写入的修订号不是持久化基线。每轮重试都从新存储代的零修订开始，
	// 避免磁盘长期不可写时仅因重试而无限抬高内存修订号。
	if (IsValid(CurrentSave))
	{
		CurrentSave->SaveRevision = 0;
		CurrentSave->SavedAtUnixSeconds = 0;
		AllSaveGames.Add(Key, CurrentSave);
	}
	ScheduleDeferredSave(UserId, Key, RobotFailedSaveRetrySeconds);
}

void USaveGameSubsystem::RecoverFromRevisionConflict(const FString& Key,
	const FUniqueNetIdRepl& UserId, const FString& SlotName)
{
	FRobotSaveCandidate NewestLocal = LoadLocalCandidate(UserId, SlotName);
	if (NewestLocal.bValid && IsExpectedSaveClass(NewestLocal.SaveGame))
	{
		AllSaveGames.Add(Key, NewestLocal.SaveGame);
		RevisionConflictedSaveKeys.Remove(Key);
		RecreatedStorageKeys.Remove(Key);
		DirtySaveKeys.Remove(Key);
		NotifySaveRecovery(UserId, TEXT("Save.RevisionConflictRecovered"),
			NSLOCTEXT("RobotPrompt", "SaveRevisionConflictRecovered",
				"检测到磁盘中有更新的存档，已保留更新版本并放弃未落盘的旧修改。"));
		UE_LOG(LogTemp, Warning, TEXT("修订冲突已使用磁盘最新版本恢复：%s Revision=%lld"),
			*Key, NewestLocal.Revision);
		return;
	}

	// 只有“声明更新但完整内容也无法读取”时才隔离并建新档；绝不以旧内存覆盖未知的新版本。
	RevisionConflictedSaveKeys.Remove(Key);
	CreateFreshSave(UserId, SlotName, Key, true, true, TEXT("RevisionConflictReloadFailed"));
}

void USaveGameSubsystem::ScheduleDeferredSave(const FUniqueNetIdRepl& UserId, const FString& Key,
	const float DelaySeconds)
{
	if (bIsDeinitializing)
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	DebouncedSaveUsers.Add(Key, UserId);
	FTimerHandle& TimerHandle = DebouncedSaveTimers.FindOrAdd(Key);
	World->GetTimerManager().ClearTimer(TimerHandle);
	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([WeakThis, UserId, Key]()
	{
		if (USaveGameSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->DebouncedSaveTimers.Remove(Key);
			Subsystem->DebouncedSaveUsers.Remove(Key);
			Subsystem->ServerSaveGame(UserId, FRobotWriteSaveCallback());
		}
	}), FMath::Max(0.1f, DelaySeconds), false);
}

void USaveGameSubsystem::NotifySaveRecovery(const FUniqueNetIdRepl& UserId, const FName Code,
	const FText& Message)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		ARobotPlayerController* Controller = Cast<ARobotPlayerController>(It->Get());
		if (!Controller || (UserId.IsValid() && (!Controller->PlayerState
			|| !RobotPlayerIdentity::Matches(Controller->PlayerState->GetUniqueId(), UserId))))
		{
			continue;
		}
		Controller->NotifyClientPrompt(Code, Message, ERobotPromptSeverity::Warning);
	}
}

FRobotLoadSaveDetailedCallback USaveGameSubsystem::GuardLoadCallback(
	const FUniqueNetIdRepl& UserId, FRobotLoadSaveDetailedCallback Callback) const
{
	if (!Callback)
	{
		return Callback;
	}
	const UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!Server)
	{
		return Callback;
	}
	const FRobotPlayerLifecycleContext Context = Server->CaptureLifecycleContext(UserId);
	if (!Context.IsValid())
	{
		return Callback;
	}
	const TWeakObjectPtr<UServerSubsystem> WeakServer(const_cast<UServerSubsystem*>(Server));
	return [WeakServer, Context, Callback = MoveTemp(Callback)]
		(const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* SaveGame) mutable
	{
		if (UServerSubsystem* CurrentServer = WeakServer.Get())
		{
			CurrentServer->ExecuteInLifecycleContext(Context, [Callback = MoveTemp(Callback), bSucceeded,
				bSaveNotFound, SaveGame]() mutable
			{
				if (Callback)
				{
					Callback(bSucceeded, bSaveNotFound, SaveGame);
				}
			});
			return;
		}
		if (Callback)
		{
			Callback(bSucceeded, bSaveNotFound, SaveGame);
		}
	};
}

FRobotWriteSaveCallback USaveGameSubsystem::GuardWriteCallback(
	const FUniqueNetIdRepl& UserId, FRobotWriteSaveCallback Callback) const
{
	if (!Callback)
	{
		return Callback;
	}
	const UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!Server)
	{
		return Callback;
	}
	const FRobotPlayerLifecycleContext Context = Server->CaptureLifecycleContext(UserId);
	if (!Context.IsValid())
	{
		return Callback;
	}
	const TWeakObjectPtr<UServerSubsystem> WeakServer(const_cast<UServerSubsystem*>(Server));
	return [WeakServer, Context, Callback = MoveTemp(Callback)](const bool bSucceeded) mutable
	{
		if (UServerSubsystem* CurrentServer = WeakServer.Get())
		{
			CurrentServer->ExecuteInLifecycleContext(Context, [Callback = MoveTemp(Callback), bSucceeded]() mutable
			{
				if (Callback)
				{
					Callback(bSucceeded);
				}
			});
			return;
		}
		if (Callback)
		{
			Callback(bSucceeded);
		}
	};
}

void USaveGameSubsystem::FinishLoad(const FString& Key, bool bWasSuccessful,
	const bool bSaveNotFound, UBaseSaveGame* SaveGame)
{
	ActiveLoadKeys.Remove(Key);
	TArray<FRobotLoadSaveCallback> Callbacks;
	if (TArray<FRobotLoadSaveCallback>* FoundCallbacks = LoadHandlers.Find(Key))
	{
		Callbacks = MoveTemp(*FoundCallbacks);
		LoadHandlers.Remove(Key);
	}
	TArray<FRobotLoadSaveDetailedCallback> DetailedCallbacks;
	if (TArray<FRobotLoadSaveDetailedCallback>* FoundDetailed = DetailedLoadHandlers.Find(Key))
	{
		DetailedCallbacks = MoveTemp(*FoundDetailed);
		DetailedLoadHandlers.Remove(Key);
	}
	if (bWasSuccessful && IsValid(SaveGame))
	{
		// 回调里的 Init 会立刻查询缓存，因此缓存必须先写入。
		AllSaveGames.Add(Key, SaveGame);
		RevisionConflictedSaveKeys.Remove(Key);
		if (!RecreatedStorageKeys.Contains(Key))
		{
			DirtySaveKeys.Remove(Key);
		}
	}
	else
	{
		bWasSuccessful = false;
		SaveGame = nullptr;
	}

	for (FRobotLoadSaveCallback& Callback : Callbacks)
	{
		if (Callback)
		{
			Callback(bWasSuccessful, SaveGame);
		}
	}
	for (FRobotLoadSaveDetailedCallback& Callback : DetailedCallbacks)
	{
		if (Callback)
		{
			Callback(bWasSuccessful, bSaveNotFound, SaveGame);
		}
	}
}

bool USaveGameSubsystem::ValidateLoadedPlayerIdentity(const FUniqueNetIdRepl& UserId,
	const FString& ExpectedPlayerAccountId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid() || SaveId.Scope != ERobotSaveScope::Player)
	{
		return true;
	}
	UBaseSaveGame* SaveGame = AllSaveGames.FindRef(SaveId.ToCacheKey());
	if (!SaveGame)
	{
		return true;
	}
	if (SaveGame->PlayerAccountId.IsEmpty())
	{
		// 新档在永久身份建立前允许为空；绑定后立即安排后台落盘，但不阻断玩家进入游戏。
		SaveGame->PlayerAccountId = ExpectedPlayerAccountId;
		ScheduleDeferredSave(UserId, SaveId.ToCacheKey(), 0.1f);
		return true;
	}
	if (SaveGame->PlayerAccountId == ExpectedPlayerAccountId)
	{
		IdentityConflictedSaveKeys.Remove(SaveId.ToCacheKey());
		return true;
	}
	// 身份不匹配时绝不能把旧身份的数据改绑给当前玩家。归档旧槽位并创建同类型空档，
	// 既避免串档，也不会让身份异常永久阻断登录。
	UBaseSaveGame* FreshSave = CreateFreshSave(UserId, SaveId.SlotName, SaveId.ToCacheKey(), true, true,
		TEXT("PlayerIdentityMismatch"));
	if (IsValid(FreshSave))
	{
		FreshSave->PlayerAccountId = ExpectedPlayerAccountId;
		ScheduleDeferredSave(UserId, SaveId.ToCacheKey(), 0.1f);
	}
	UE_LOG(LogTemp, Error, TEXT("玩家存档永久身份不匹配，已归档旧槽位并创建新档：%s"),
		*SaveId.ToDebugString());
	return IsValid(FreshSave) && FreshSave->PlayerAccountId == ExpectedPlayerAccountId;
}

bool USaveGameSubsystem::HasPendingWritesForUser(const FUniqueNetIdRepl& UserId) const
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid() || SaveId.Scope != ERobotSaveScope::Player)
	{
		return false;
	}
	const FString Key = SaveId.ToCacheKey();
	return PendingLocalWrites.Contains(Key) || PendingCloudWrites.Contains(Key)
		|| TimedOutCloudWriteKeys.Contains(Key) || OfflineCloudWrites.Contains(Key)
		|| UnreconciledCloudWriteKeys.Contains(Key) || DirtySaveKeys.Contains(Key)
		|| DebouncedSaveTimers.Contains(Key);
}

bool USaveGameSubsystem::EnsureSaveGameAfterLoad(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded, const bool bSaveNotFound)
{
	if (bSucceeded)
	{
		return true;
	}
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid())
	{
		return false;
	}
	return CreateFreshSave(UserId, SaveId.SlotName, SaveId.ToCacheKey(), !bSaveNotFound,
		!bSaveNotFound, bSaveNotFound ? TEXT("NotFound") : TEXT("LoadCallbackFailure")) != nullptr;
}

bool USaveGameSubsystem::QuarantineCorruptSave(const FUniqueNetIdRepl& UserId, const FString& SlotName)
{
	const FString ResolvedSlot = SlotName.IsEmpty() ? GetSlotName() : SlotName;
	const FRobotSaveId SaveId = ResolveSaveId(UserId, ResolvedSlot);
	if (!SaveId.IsValid())
	{
		return false;
	}
	int32 MovedCount = 0;
	const auto MoveAside = [this, &MovedCount](const FString& Path)
	{
		if (QuarantineFile(Path, TEXT("corrupt")))
		{
			++MovedCount;
		}
	};
	MoveAside(GetSavePath(ResolvedSlot, UserId));
	MoveAside(GetBackupSavePath(ResolvedSlot, UserId));
	MoveAside(GetSavePath(ResolvedSlot, UserId) + TEXT(".tmp"));
	if (MovedCount > 0)
	{
		AllSaveGames.Remove(SaveId.ToCacheKey());
		RevisionConflictedSaveKeys.Remove(SaveId.ToCacheKey());
		UE_LOG(LogTemp, Error, TEXT("已隔离损坏存档，避免空存档覆盖原文件：%s"), *SaveId.ToDebugString());
	}
	return MovedCount > 0;
}

bool USaveGameSubsystem::QuarantineFile(const FString& Path, const FString& Category,
	const FString& ConflictId) const
{
	if (Path.IsEmpty() || !IFileManager::Get().FileExists(*Path))
	{
		return false;
	}
	const FString GroupId = ConflictId.IsEmpty()
		? (FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S")) + TEXT("-")
			+ FGuid::NewGuid().ToString(EGuidFormats::Digits))
		: ConflictId;
	const FString RootDirectory = ConflictId.IsEmpty()
		? FPaths::Combine(FPaths::GetPath(Path), TEXT("quarantine"), GroupId)
		: FPaths::Combine(FPaths::GetPath(Path), TEXT("conflicts"), GroupId);
	IFileManager::Get().MakeDirectory(*RootDirectory, true);
	const FString Destination = FPaths::Combine(RootDirectory,
		FPaths::GetCleanFilename(Path) + TEXT(".") + Category);
	if (!IFileManager::Get().Move(*Destination, *Path, true, true))
	{
		UE_LOG(LogTemp, Error, TEXT("无法隔离存档文件，保留原文件并继续：%s"), *Path);
		return false;
	}
	UE_LOG(LogTemp, Warning, TEXT("存档文件已隔离：%s -> %s"), *Path, *Destination);
	return true;
}

bool USaveGameSubsystem::ArchiveConflictBranch(const FString& Path, const TArray<uint8>& Data,
	const FString& ConflictId) const
{
	if (Path.IsEmpty() || Data.IsEmpty() || ConflictId.IsEmpty())
	{
		return false;
	}
	if (IFileManager::Get().FileExists(*Path))
	{
		return QuarantineFile(Path, TEXT("branch"), ConflictId);
	}
	const FString Directory = FPaths::Combine(FPaths::GetPath(Path), TEXT("conflicts"), ConflictId);
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Destination = FPaths::Combine(Directory,
		FPaths::GetCleanFilename(Path) + TEXT(".branch"));
	bool bRevisionConflict = false;
	return WriteLocalDataToPath(Destination, Destination + TEXT(".bak"), Data, 0, false,
		bRevisionConflict, 0.25f);
}

void USaveGameSubsystem::Server_SaveSaveGame(const FUniqueNetIdRepl& UserId, UBaseSaveGame* InSaveGame,
	const FRobotWriteSaveCallback& RawOnSaveComplete)
{
	const FRobotWriteSaveCallback OnSaveComplete = GuardWriteCallback(UserId, RawOnSaveComplete);
	if (bIsDeinitializing)
	{
		if (OnSaveComplete) OnSaveComplete(false);
		return;
	}
	if (!IsValid(InSaveGame))
	{
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}
	// 平台身份仍用于定位本地/云存档；实际玩家身份由服务器生命周期绑定并写入存档元数据。
	if (UserId.IsValid())
	{
		if (const UGameInstance* GameInstance = GetGameInstance())
		{
			if (const UServerSubsystem* Server = GameInstance->GetSubsystem<UServerSubsystem>())
			{
				// 角色档案绑定完成前可能拿不到账号 ID，不能用空值覆盖已绑定的存档元数据。
				const FString BoundAccountId = Server->GetPlayerAccountId(UserId);
				if (!BoundAccountId.IsEmpty())
				{
					InSaveGame->PlayerAccountId = BoundAccountId;
				}
			}
		}
	}

	const FString SlotName = GetSlotName();
	const FRobotSaveId SaveId = ResolveSaveId(UserId, SlotName);
	if (!SaveId.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝保存无效存档 ID：%s"), *SaveId.ToDebugString());
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}
	const FString SaveKey = SaveId.ToCacheKey();
	if (RetiredSaveObjects.Contains(InSaveGame))
	{
		UE_LOG(LogTemp, Warning, TEXT("拒绝迟到回调保存已退役的存档对象：%s"), *SaveId.ToDebugString());
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}
	if (UBaseSaveGame* CurrentSave = AllSaveGames.FindRef(SaveKey);
		IsValid(CurrentSave) && CurrentSave != InSaveGame)
	{
		RetiredSaveObjects.Add(InSaveGame);
		UE_LOG(LogTemp, Warning, TEXT("拒绝非当前代存档对象覆盖缓存：%s"), *SaveId.ToDebugString());
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}
	AllSaveGames.Add(SaveKey, InSaveGame);
	DirtySaveKeys.Add(SaveKey);
	if (RevisionConflictedSaveKeys.Contains(SaveKey)
		&& !AuthorizedConflictResolutionWriteKeys.Contains(SaveKey))
	{
		UE_LOG(LogTemp, Warning, TEXT("拒绝修订冲突恢复期间的旧工作副本写入：%s"), *SaveId.ToDebugString());
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}
	if (IdentityConflictedSaveKeys.Contains(SaveKey))
	{
		CreateFreshSave(UserId, SlotName, SaveKey, true, true, TEXT("PreexistingIdentityConflict"));
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}
	const int64 ExpectedBaseRevision = InSaveGame->SaveRevision;
	TArray<uint8> FileData;
	if (!BuildSaveData(InSaveGame, FileData) || FileData.IsEmpty())
	{
		// 业务校验、版本或序列化本身失败时，继续重试同一对象永远不会成功。
		// 归档旧槽位并替换为同类型新档；原业务仍收到失败以执行自己的事务回滚。
		CreateFreshSave(UserId, SlotName, SaveKey, true, true,
			TEXT("SerializationOrValidationFailed"));
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}

	TArray<uint8> CloudData = FileData;
	TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	QueueLocalWrite(UserId, SlotName, MoveTemp(FileData), ExpectedBaseRevision,
		[WeakThis, UserId, SlotName, CloudData = MoveTemp(CloudData), OnSaveComplete](const bool bLocalSucceeded, const bool bRevisionConflict) mutable
		{
			USaveGameSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem || !bLocalSucceeded)
			{
				if (OnSaveComplete)
				{
					OnSaveComplete(false);
				}
				return;
			}
			if (Subsystem->CanUseCloudForUser(UserId))
			{
				// 本地权威文件已经原子落盘，业务保存到这里即完成。云同步只登记后台任务，
				// 绝不能让云超时/重试拖住事务回调或玩家退出生命周期。
				Subsystem->QueueCloudWrite(UserId, SlotName, MoveTemp(CloudData), true,
					FRobotWriteSaveCallback());
				if (OnSaveComplete) OnSaveComplete(true);
				return;
			}
			if (Subsystem->ShouldUseCloudForUser(UserId))
			{
				Subsystem->CacheOfflineCloudWrite(UserId, SlotName, CloudData);
			}
			if (OnSaveComplete)
			{
				OnSaveComplete(true);
			}
		});
}

bool USaveGameSubsystem::SaveLocalData(const FUniqueNetIdRepl& UserId, const FString& SlotName, const TArray<uint8>& Data) const
{
	const FString Path = GetSavePath(SlotName, UserId);
	bool bRevisionConflict = false;
	return WriteLocalDataToPath(Path, GetBackupSavePath(SlotName, UserId), Data, 0, false, bRevisionConflict);
}

bool USaveGameSubsystem::WriteLocalDataToPath(const FString& Path, const FString& BackupPath, const TArray<uint8>& Data,
	const int64 ExpectedBaseRevision, const bool bCheckRevision, bool& bOutRevisionConflict,
	const float LockTimeoutSeconds)
{
	bOutRevisionConflict = false;
	int64 UnusedDataRevision = 0;
	if (!TryReadValidEnvelopeRevision(Data, UnusedDataRevision))
	{
		// 统一完整性规则：损坏数据不能进入任何落盘路径，即使它的头部 Revision 很高。
		return false;
	}
	const FString MutexName = FString::Printf(TEXT("RobotSave_%08X"), GetTypeHash(Path.ToLower()));
	FSystemWideCriticalSection SystemWideLock(MutexName, FTimespan::FromSeconds(FMath::Max(0.1f, LockTimeoutSeconds)));
	if (!SystemWideLock.IsValid())
	{
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.MakeDirectory(*FPaths::GetPath(Path), true))
	{
		return false;
	}
	if (bCheckRevision)
	{
		const TArray<FString> ExistingPaths{Path, BackupPath, Path + TEXT(".tmp")};
		for (const FString& ExistingPath : ExistingPaths)
		{
			if (!FileManager.FileExists(*ExistingPath)) continue;
			TArray<uint8> ExistingData;
			const bool bReadSucceeded = FFileHelper::LoadFileToArray(ExistingData, *ExistingPath);
			int64 ExistingRevision = 0;
			if (!bReadSucceeded || !TryReadValidEnvelopeRevision(ExistingData, ExistingRevision))
			{
				// 损坏/不可读文件先隔离，绝不让它以“高 Revision”阻塞正常新数据。
				const FString QuarantineDirectory = FPaths::Combine(
					FPaths::GetPath(ExistingPath), TEXT("quarantine"),
					FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S")) + TEXT("-")
					+ FGuid::NewGuid().ToString(EGuidFormats::Digits));
				FileManager.MakeDirectory(*QuarantineDirectory, true);
				const FString QuarantinePath = FPaths::Combine(QuarantineDirectory,
					FPaths::GetCleanFilename(ExistingPath));
				if (FileManager.Move(*QuarantinePath, *ExistingPath, true, true))
				{
					UE_LOG(LogTemp, Warning, TEXT("已隔离损坏落盘候选并继续写入：%s -> %s"),
						*ExistingPath, *QuarantinePath);
				}
				continue;
			}
			if (ExistingRevision > ExpectedBaseRevision)
			{
				bOutRevisionConflict = true;
				UE_LOG(LogTemp, Error,
					TEXT("拒绝覆盖有效的更新存档候选：%s（磁盘=%lld，当前基线=%lld）"),
					*ExistingPath, ExistingRevision, ExpectedBaseRevision);
				return false;
			}
		}
	}

	const FString TemporaryPath = Path + TEXT(".tmp");
	FArchive* TemporaryWriter = FileManager.CreateFileWriter(*TemporaryPath, FILEWRITE_EvenIfReadOnly);
	if (!TemporaryWriter)
	{
		return false;
	}
	TemporaryWriter->Serialize(const_cast<uint8*>(Data.GetData()), Data.Num());
	TemporaryWriter->Flush();
	const bool bTemporaryWriteSucceeded = !TemporaryWriter->IsError();
	TemporaryWriter->Close();
	delete TemporaryWriter;
	if (!bTemporaryWriteSucceeded)
	{
		FileManager.Delete(*TemporaryPath, false, true, true);
		return false;
	}
	const bool bHadExistingSave = FileManager.FileExists(*Path);
	if (bHadExistingSave)
	{
		FileManager.Delete(*BackupPath, false, true, true);
		if (!FileManager.Move(*BackupPath, *Path, true, true, false, true))
		{
			FileManager.Delete(*TemporaryPath, false, true, true);
			return false;
		}
	}
	const bool bMoved = FileManager.Move(*Path, *TemporaryPath, true, true, false, true);
	if (!bMoved)
	{
		FileManager.Delete(*TemporaryPath, false, true, true);
		if (bHadExistingSave && FileManager.FileExists(*BackupPath))
		{
			FileManager.Move(*Path, *BackupPath, true, true, false, true);
		}
	}
	return bMoved;
}

bool USaveGameSubsystem::WriteAtomicBytesToPath(const FString& Path, const FString& BackupPath,
	const TArray<uint8>& Data, const float LockTimeoutSeconds)
{
	if (Path.IsEmpty() || Data.IsEmpty())
	{
		return false;
	}
	const FString MutexName = FString::Printf(TEXT("RobotSaveState_%08X"), GetTypeHash(Path.ToLower()));
	FSystemWideCriticalSection SystemWideLock(MutexName,
		FTimespan::FromSeconds(FMath::Max(0.1f, LockTimeoutSeconds)));
	if (!SystemWideLock.IsValid())
	{
		return false;
	}
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.MakeDirectory(*FPaths::GetPath(Path), true))
	{
		return false;
	}
	const FString TemporaryPath = Path + TEXT(".tmp");
	FArchive* Writer = FileManager.CreateFileWriter(*TemporaryPath, FILEWRITE_EvenIfReadOnly);
	if (!Writer)
	{
		return false;
	}
	Writer->Serialize(const_cast<uint8*>(Data.GetData()), Data.Num());
	Writer->Flush();
	const bool bWriteSucceeded = !Writer->IsError();
	Writer->Close();
	delete Writer;
	if (!bWriteSucceeded)
	{
		FileManager.Delete(*TemporaryPath, false, true, true);
		return false;
	}
	if (FileManager.FileExists(*Path))
	{
		FileManager.Delete(*BackupPath, false, true, true);
		if (!FileManager.Move(*BackupPath, *Path, true, true, false, true))
		{
			FileManager.Delete(*TemporaryPath, false, true, true);
			return false;
		}
	}
	if (!FileManager.Move(*Path, *TemporaryPath, true, true, false, true))
	{
		FileManager.Delete(*TemporaryPath, false, true, true);
		return false;
	}
	return true;
}

void USaveGameSubsystem::QueueLocalWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, TArray<uint8>&& Data,
	const int64 ExpectedBaseRevision, FRobotLocalWriteCallback Completion)
{
	if (!PreflightLocalWrite(UserId, SlotName, Data))
	{
		if (Completion)
		{
			Completion(false, false);
		}
		return;
	}
	const FString Key = GetUserIdSlotName(SlotName, UserId);
	FRobotPendingLocalWrites& Pending = PendingLocalWrites.FindOrAdd(Key);
	FRobotLocalWriteRequest& Request = Pending.Requests.AddDefaulted_GetRef();
	Request.UserId = UserId;
	Request.SlotName = SlotName;
	Request.Data = MoveTemp(Data);
	Request.ExpectedBaseRevision = ExpectedBaseRevision;
	Request.Completion = MoveTemp(Completion);
	if (!Pending.bWriteActive)
	{
		StartLocalWrite(Key);
	}
}

void USaveGameSubsystem::StartLocalWrite(const FString& Key)
{
	FRobotPendingLocalWrites* Pending = PendingLocalWrites.Find(Key);
	if (!Pending || Pending->bWriteActive || Pending->Requests.IsEmpty())
	{
		return;
	}
	Pending->bWriteActive = true;
	const FRobotLocalWriteRequest& Request = Pending->Requests[0];
	const FString Path = GetSavePath(Request.SlotName, Request.UserId);
	const FString BackupPath = GetBackupSavePath(Request.SlotName, Request.UserId);
	TArray<uint8> Data = Request.Data;
	const int64 ExpectedBaseRevision = Request.ExpectedBaseRevision;
	TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	Async(EAsyncExecution::ThreadPool, [WeakThis, Key, Path, BackupPath, Data = MoveTemp(Data), ExpectedBaseRevision]()
	{
		bool bRevisionConflict = false;
		const bool bSucceeded = WriteLocalDataToPath(Path, BackupPath, Data, ExpectedBaseRevision, true, bRevisionConflict);
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Key, bSucceeded, bRevisionConflict]()
		{
			if (USaveGameSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->FinishLocalWrite(Key, bSucceeded, bRevisionConflict);
			}
		});
	});
}

void USaveGameSubsystem::FinishLocalWrite(const FString& Key, const bool bSucceeded, const bool bRevisionConflict)
{
	FRobotPendingLocalWrites* Pending = PendingLocalWrites.Find(Key);
	if (!Pending || Pending->Requests.IsEmpty())
	{
		return;
	}
	if (!bSucceeded && !bRevisionConflict
		&& Pending->Requests[0].RetryCount < RobotLocalWriteRetryCount)
	{
		++Pending->Requests[0].RetryCount;
		Pending->bWriteActive = false;
		UE_LOG(LogTemp, Warning, TEXT("本地存档写入失败，准备第 %d/%d 次重试：%s"),
			Pending->Requests[0].RetryCount, RobotLocalWriteRetryCount, *Key);
		StartLocalWrite(Key);
		return;
	}
	const FUniqueNetIdRepl FailedUserId = Pending->Requests[0].UserId;
	const FString FailedSlotName = Pending->Requests[0].SlotName;
	FRobotLocalWriteCallback Completion = MoveTemp(Pending->Requests[0].Completion);
	Pending->Requests.RemoveAt(0);
	Pending->bWriteActive = false;
	TArray<FRobotLocalWriteCallback> CancelledCompletions;
	// 任一写入失败后，后续请求是在失败事务尚未回滚时提前序列化的，不能继续落盘。
	// 统一取消并回调失败，让各业务按自己的事务增量逆向恢复当前内存状态。
	if (!bSucceeded)
	{
		for (FRobotLocalWriteRequest& Request : Pending->Requests)
		{
			CancelledCompletions.Add(MoveTemp(Request.Completion));
		}
		PendingLocalWrites.Remove(Key);
	}
	else if (Pending->Requests.IsEmpty())
	{
		PendingLocalWrites.Remove(Key);
	}
	if (!bSucceeded)
	{
		if (bRevisionConflict)
		{
			// 回滚回调执行期间仍允许读取旧工作副本，但禁止它再次排队写盘。
			RevisionConflictedSaveKeys.Add(Key);
		}
		// 后加入的快照包含前面事务的结果，失败时必须按栈顺序先撤销后续事务。
		for (int32 Index = CancelledCompletions.Num() - 1; Index >= 0; --Index)
		{
			if (CancelledCompletions[Index])
			{
				CancelledCompletions[Index](false, bRevisionConflict);
			}
		}
		if (Completion)
		{
			Completion(false, bRevisionConflict);
		}
		if (bRevisionConflict)
		{
			// 冲突不是磁盘损坏：磁盘上的 revision 更高，必须重新加载它，不能把旧内存
			// 归档后重建并写回。先让业务回滚未落盘事务，再以本地/云候选重新填充工作副本。
			DirtySaveKeys.Remove(Key);
			if (UBaseSaveGame* CurrentSave = AllSaveGames.FindRef(Key))
			{
				RetiredSaveObjects.Add(CurrentSave);
			}
			AllSaveGames.Remove(Key);
			RecoverFromRevisionConflict(Key, FailedUserId, FailedSlotName);
		}
		else
		{
			RecreateStorageAfterWriteFailure(Key, FailedUserId, FailedSlotName, TEXT("LocalWriteFailed"));
		}
		return;
	}
	RecreatedStorageKeys.Remove(Key);
	DirtySaveKeys.Remove(Key);
	RevisionConflictedSaveKeys.Remove(Key);
	if (Completion)
	{
		Completion(true, false);
	}
	if (FRobotPendingLocalWrites* Remaining = PendingLocalWrites.Find(Key))
	{
		if (!Remaining->bWriteActive && !Remaining->Requests.IsEmpty())
		{
			StartLocalWrite(Key);
		}
	}
}

void USaveGameSubsystem::QueueCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, TArray<uint8>&& Data, bool bLocalBackupSucceeded, const FRobotWriteSaveCallback& Callback)
{
	const FString Key = GetUserIdSlotName(SlotName, UserId);
	if (PendingCloudConflictData.Contains(Key))
	{
		// 冲突未由玩家确认前，云端不能被本机分支静默覆盖；本地保存仍视为成功。
		UE_LOG(LogTemp, Warning, TEXT("云同步因未解决的本地/云端冲突暂停：%s"), *Key);
		if (Callback)
		{
			Callback(bLocalBackupSucceeded);
		}
		return;
	}
	const FRobotSaveCandidate DataCandidate = ParseSaveData(Data);
	if (!DataCandidate.bValid || !IsExpectedSaveClass(DataCandidate.SaveGame))
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝无效数据进入云上传队列：%s"), *Key);
		if (Callback) Callback(bLocalBackupSucceeded);
		return;
	}
	if (UnreconciledCloudWriteKeys.Contains(Key))
	{
		// 跨重启上传日志尚未和云端完成三方比较。允许本地继续产生更新版本，但只能
		// 合并到持久化待上传分支，禁止未知云分支被静默覆盖。
		CacheOfflineCloudWrite(UserId, SlotName, Data);
		if (Callback) Callback(bLocalBackupSucceeded);
		return;
	}
	if (const FRobotOfflineCloudWrite* Offline = OfflineCloudWrites.Find(Key))
	{
		const FRobotSaveCandidate OfflineCandidate = ParseSaveData(Offline->Data);
		if (OfflineCandidate.bValid && OfflineCandidate.Revision > DataCandidate.Revision)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("忽略低于离线待上传版本的云写请求：%s New=%lld Pending=%lld"),
				*Key, DataCandidate.Revision, OfflineCandidate.Revision);
			if (Callback) Callback(bLocalBackupSucceeded);
			return;
		}
	}
	if (const FRobotPendingCloudWrite* ExistingPending = PendingCloudWrites.Find(Key))
	{
		const int64 HighestQueuedRevision = ExistingPending->bHasQueuedWrite
			? FMath::Max(ExistingPending->ActiveRevision, ExistingPending->QueuedRevision)
			: ExistingPending->ActiveRevision;
		if (HighestQueuedRevision > DataCandidate.Revision)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("忽略 revision 倒退的云写请求：%s New=%lld Queued=%lld"),
				*Key, DataCandidate.Revision, HighestQueuedRevision);
			if (Callback) Callback(bLocalBackupSucceeded);
			return;
		}
		const TArray<uint8>& HighestQueuedData = ExistingPending->bHasQueuedWrite
			&& ExistingPending->QueuedRevision >= ExistingPending->ActiveRevision
			? ExistingPending->QueuedData : ExistingPending->ActiveData;
		if (HighestQueuedRevision == DataCandidate.Revision && HighestQueuedData != Data)
		{
			// 单调 revision 相同却内容不同，说明出现了并发分支。保留正在上传的分支，
			// 当前本地分支仍在 main/bak 中；暂停后续云写，禁止最后到达者静默覆盖。
			PendingCloudConflictData.Add(Key, HighestQueuedData);
			UE_LOG(LogTemp, Error,
				TEXT("云上传队列检测到相同 revision 的不同内容，已暂停该槽位：%s"), *Key);
			if (Callback) Callback(bLocalBackupSucceeded);
			return;
		}
		if (HighestQueuedRevision == DataCandidate.Revision && HighestQueuedData == Data)
		{
			if (Callback) Callback(bLocalBackupSucceeded);
			return;
		}
	}
	// 每次云写开始前都保存上传日志；只有平台明确回报成功后才删除，进程退出不会丢失待上传状态。
	if (!PersistOfflineCloudWrite(UserId, SlotName, Data))
	{
		UE_LOG(LogTemp, Error, TEXT("无法持久化云上传日志：%s"), *Key);
	}
	FRobotCloudSyncSnapshot UploadState;
	UploadState.State = ESaveCloudSyncState::Uploading;
	UploadState.Data = Data;
	PersistCloudSyncState(UserId, SlotName, UploadState);
	// 新数据总是覆盖同槽位旧的离线待上传数据。
	OfflineCloudWrites.Remove(Key);
	if (TimedOutCloudWriteKeys.Contains(Key))
	{
		// 平台回调没有请求序号。旧请求超时后，同进程绝不能对同一文件启动新请求，
		// 否则迟到的旧回调会被误认为新请求成功。最新数据只保留在持久化上传日志中。
		CacheOfflineCloudWrite(UserId, SlotName, Data);
		if (Callback)
		{
			Callback(bLocalBackupSucceeded);
		}
		return;
	}
	if (FRobotPendingCloudWrite* Pending = PendingCloudWrites.Find(Key))
	{
		Pending->QueuedData = MoveTemp(Data);
		Pending->QueuedRevision = DataCandidate.bValid ? DataCandidate.Revision : 0;
		Pending->bQueuedLocalBackupSucceeded = bLocalBackupSucceeded;
		Pending->bHasQueuedWrite = true;
		if (Callback)
		{
			Pending->QueuedCallbacks.Add(Callback);
		}
		return;
	}

	FRobotPendingCloudWrite& Pending = PendingCloudWrites.Add(Key);
	Pending.UserId = UserId;
	Pending.SlotName = SlotName;
	Pending.ActiveData = MoveTemp(Data);
	Pending.bActiveLocalBackupSucceeded = bLocalBackupSucceeded;
	Pending.ActiveRevision = DataCandidate.bValid ? DataCandidate.Revision : 0;
	Pending.MaxCloudRetries = FMath::Clamp(USaveGameSetting::Get()->CloudWriteRetryCount, 0, 10);
	if (Callback)
	{
		Pending.ActiveCallbacks.Add(Callback);
	}
	StartCloudWrite(Key);
}

void USaveGameSubsystem::StartCloudWrite(const FString& Key)
{
	EnsureCloudDelegates();
	FRobotPendingCloudWrite* Pending = PendingCloudWrites.Find(Key);
	const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
	if (!Pending || !Pending->UserId.IsValid() || !UserCloud.IsValid() || !OnSaveGameCompleteDelegateHandle.IsValid())
	{
		FinishCloudWrite(Key, false);
		return;
	}
	const bool bWriteStarted = UserCloud->WriteUserFile(*Pending->UserId, Pending->SlotName, Pending->ActiveData);
	if (!bWriteStarted)
	{
		FinishCloudWrite(Key, false);
		return;
	}
	if (UWorld* World = GetWorld(); World && PendingCloudWrites.Contains(Key))
	{
		const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
		FTimerHandle& TimeoutHandle = CloudWriteTimeoutTimers.FindOrAdd(Key);
		World->GetTimerManager().SetTimer(TimeoutHandle, FTimerDelegate::CreateLambda([WeakThis, Key]()
		{
			if (USaveGameSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->HandleCloudWriteTimeout(Key);
			}
		}), FMath::Max(5.0f, USaveGameSetting::Get()->CloudOperationTimeoutSeconds), false);
		return;
	}
	// 请求已由平台接受但当前无法安装超时定时器时，立即转为持久化待上传状态；
	// 迟到平台回调只负责解除隔离，不能让业务回调永久悬挂。
	HandleCloudWriteTimeout(Key);
}

void USaveGameSubsystem::OnSaveGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName)
{
	const FUniqueNetIdRepl UserIdRepl = UserId;
	const FString Key = GetUserIdSlotName(FileName, UserIdRepl);
	if (TimedOutCloudWriteKeys.Remove(Key) > 0)
	{
		// 这是已经超时请求的迟到回调。只解除隔离并重新上传持久化的最新版本，
		// 不能把旧回调应用到新的写请求上。
		FlushOfflineCloudWrites();
		return;
	}
	FinishCloudWrite(Key, bWasSuccessful);
}

void USaveGameSubsystem::FinishCloudWrite(const FString& Key, bool bCloudSucceeded)
{
	if (UWorld* World = GetWorld())
	{
		if (FTimerHandle* TimeoutHandle = CloudWriteTimeoutTimers.Find(Key))
		{
			World->GetTimerManager().ClearTimer(*TimeoutHandle);
		}
	}
	CloudWriteTimeoutTimers.Remove(Key);
	FRobotPendingCloudWrite* Pending = PendingCloudWrites.Find(Key);
	if (!Pending)
	{
		return;
	}
	if (!bCloudSucceeded && Pending->CloudRetryCount < Pending->MaxCloudRetries)
	{
		++Pending->CloudRetryCount;
		UE_LOG(LogTemp, Warning, TEXT("云存档写入失败，准备第 %d/%d 次重试：%s"),
			Pending->CloudRetryCount, Pending->MaxCloudRetries, *Key);
		StartCloudWrite(Key);
		return;
	}
	if (!bCloudSucceeded)
	{
		UE_LOG(LogTemp, Error, TEXT("云存档写入失败且重试结束，保留本地缓存：%s"), *Key);
		CacheOfflineCloudWrite(Pending->UserId, Pending->SlotName, Pending->ActiveData);
	}
	else if (!Pending->bHasQueuedWrite)
	{
		FRobotCloudSyncSnapshot IdleState;
		IdleState.State = ESaveCloudSyncState::Idle;
		IdleState.RequestId = 0;
		PersistCloudSyncState(Pending->UserId, Pending->SlotName, IdleState);
		OfflineCloudWrites.Remove(Key);
		RemovePersistedOfflineCloudWrite(Pending->UserId, Pending->SlotName);
		RemoveCloudSyncState(Pending->UserId, Pending->SlotName);
	}
	if (bCloudSucceeded && Pending->ActiveRevision > 0)
	{
		CommitCloudBaseRevision(Key, Pending->ActiveRevision);
	}

	TArray<FRobotWriteSaveCallback> CompletedCallbacks = MoveTemp(Pending->ActiveCallbacks);
	const bool bCompletedSuccessfully = bCloudSucceeded || Pending->bActiveLocalBackupSucceeded;
	const bool bStartQueuedWrite = Pending->bHasQueuedWrite;
	if (bStartQueuedWrite)
	{
		Pending->ActiveData = MoveTemp(Pending->QueuedData);
		Pending->ActiveCallbacks = MoveTemp(Pending->QueuedCallbacks);
		Pending->bActiveLocalBackupSucceeded = Pending->bQueuedLocalBackupSucceeded;
		Pending->ActiveRevision = Pending->QueuedRevision;
		Pending->QueuedRevision = 0;
		Pending->CloudRetryCount = 0;
		Pending->MaxCloudRetries = FMath::Clamp(USaveGameSetting::Get()->CloudWriteRetryCount, 0, 10);
		Pending->bQueuedLocalBackupSucceeded = false;
		Pending->bHasQueuedWrite = false;
		// 活动写完成后仍有更新版本排队时，上传日志必须保持为更新版本。
		PersistOfflineCloudWrite(Pending->UserId, Pending->SlotName, Pending->ActiveData);
		FRobotCloudSyncSnapshot UploadState;
		UploadState.State = ESaveCloudSyncState::Uploading;
		UploadState.Data = Pending->ActiveData;
		PersistCloudSyncState(Pending->UserId, Pending->SlotName, UploadState);
	}
	else
	{
		PendingCloudWrites.Remove(Key);
	}

	for (FRobotWriteSaveCallback& Callback : CompletedCallbacks)
	{
		if (Callback)
		{
			Callback(bCompletedSuccessfully);
		}
	}
	if (bStartQueuedWrite)
	{
		StartCloudWrite(Key);
	}
}

void USaveGameSubsystem::HandleCloudWriteTimeout(const FString& Key)
{
	CloudWriteTimeoutTimers.Remove(Key);
	FRobotPendingCloudWrite* Pending = PendingCloudWrites.Find(Key);
	if (!Pending)
	{
		return;
	}
	// 平台完成回调不包含请求序号。超时后不能立即在同一 Key 上发起下一次写入，
	// 否则迟到的旧回调可能被误认为新请求成功。先移除活动请求并把最新数据放入离线队列。
	const FUniqueNetIdRepl UserId = Pending->UserId;
	const FString SlotName = Pending->SlotName;
	const TArray<uint8> LatestData = Pending->bHasQueuedWrite ? Pending->QueuedData : Pending->ActiveData;
	TArray<FRobotWriteSaveCallback> Callbacks = MoveTemp(Pending->ActiveCallbacks);
	Callbacks.Append(MoveTemp(Pending->QueuedCallbacks));
	const bool bLocalSucceeded = Pending->bActiveLocalBackupSucceeded
		|| (Pending->bHasQueuedWrite && Pending->bQueuedLocalBackupSucceeded);
	PendingCloudWrites.Remove(Key);
	TimedOutCloudWriteKeys.Add(Key);
	CacheOfflineCloudWrite(UserId, SlotName, LatestData);
	UE_LOG(LogTemp, Warning, TEXT("云存档写入回调超时，已保留最新本地上传缓存：%s"), *Key);
	for (FRobotWriteSaveCallback& Callback : Callbacks)
	{
		if (Callback)
		{
			Callback(bLocalSucceeded);
		}
	}
}

void USaveGameSubsystem::CacheOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName,
	const TArray<uint8>& Data)
{
	if (!UserId.IsValid() || SlotName.IsEmpty() || Data.IsEmpty())
	{
		return;
	}
	const FString Key = GetUserIdSlotName(SlotName, UserId);
	const FRobotSaveCandidate NewCandidate = ParseSaveData(Data);
	if (!NewCandidate.bValid || !IsExpectedSaveClass(NewCandidate.SaveGame))
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝无效数据进入离线云日志：%s"), *Key);
		return;
	}
	FRobotOfflineCloudWrite& Pending = OfflineCloudWrites.FindOrAdd(Key);
	if (!Pending.Data.IsEmpty())
	{
		const FRobotSaveCandidate ExistingCandidate = ParseSaveData(Pending.Data);
		if (ExistingCandidate.bValid && ExistingCandidate.Revision > NewCandidate.Revision)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("保留较新的离线云日志，拒绝 revision 倒退：%s New=%lld Existing=%lld"),
				*Key, NewCandidate.Revision, ExistingCandidate.Revision);
			return;
		}
		if (ExistingCandidate.bValid && ExistingCandidate.Revision == NewCandidate.Revision
			&& Pending.Data != Data)
		{
			const FString ConflictId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
			const FString ExistingPath = GetOfflineCloudWritePath(SlotName, UserId);
			const bool bOldArchived = ArchiveConflictBranch(ExistingPath, Pending.Data, ConflictId);
			const bool bNewArchived = ArchiveConflictBranch(ExistingPath + TEXT(".incoming"), Data, ConflictId);
			PendingCloudConflictData.Add(Key, Data);
			FRobotCloudSyncSnapshot ConflictState;
			ConflictState.State = ESaveCloudSyncState::ConflictPending;
			ConflictState.Data = Pending.Data;
			ConflictState.SecondaryData = Data;
			PersistCloudSyncState(UserId, SlotName, ConflictState);
			UE_LOG(LogTemp, Error, TEXT("离线云日志出现相同 revision 的不同内容，已%s归档并等待显式选择：%s"),
				bOldArchived && bNewArchived ? TEXT("完成") : TEXT("尝试"), *Key);
			UnreconciledCloudWriteKeys.Add(Key);
			return;
		}
	}
	Pending.UserId = UserId;
	Pending.SlotName = SlotName;
	Pending.Data = Data;
	Pending.State = ESaveCloudSyncState::Reconciling;
	Pending.NextRetryUnixSeconds = 0;
	UnreconciledCloudWriteKeys.Add(Key);
	if (!PersistOfflineCloudWrite(UserId, SlotName, Data))
	{
		UE_LOG(LogTemp, Error, TEXT("断网云存档上传日志写入失败：%s"), *Key);
	}
	FRobotCloudSyncSnapshot State;
	State.State = ESaveCloudSyncState::Reconciling;
	State.RequestId = Pending.RequestId;
	State.RetryCount = Pending.RetryCount;
	State.Data = Pending.Data;
	PersistCloudSyncState(UserId, SlotName, State);
	if (UWorld* World = GetWorld(); World && !World->GetTimerManager().IsTimerActive(OfflineCloudRetryTimer))
	{
		World->GetTimerManager().SetTimer(OfflineCloudRetryTimer, this,
			&USaveGameSubsystem::FlushOfflineCloudWrites, 5.0f, true);
	}
}

void USaveGameSubsystem::StartCloudReconciliation(const FString& Key,
	const FRobotOfflineCloudWrite& Pending)
{
	if (ActiveLoadKeys.Contains(Key) || PendingCloudReconciliationReads.Contains(Key)
		|| AwaitingLateCloudReconciliationReads.Contains(Key)
		|| !CanUseCloudForUser(Pending.UserId)
		|| Pending.NextRetryUnixSeconds > FDateTime::UtcNow().ToUnixTimestamp())
	{
		return;
	}
	EnsureCloudDelegates();
	const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
	if (!UserCloud.IsValid() || !OnLoadGameCompleteDelegateHandle.IsValid())
	{
		return;
	}
	// OSS 的 ReadUserFile 完成回调没有平台 RequestId。这里为每个状态机迁移生成
	// 本地代次并落盘；定时器和本系统发出的枚举/读取只接受当前代次。底层若把多个
	// 同名请求合并，仍以“先枚举确认存在、同槽串行”为安全边界。
	uint64& NextRequestId = NextCloudRequestIds.FindOrAdd(Key);
	const uint64 RequestId = ++NextRequestId;
	ActiveCloudReconciliationRequestIds.Add(Key, RequestId);
	PendingCloudReconciliationReads.Add(Key);
	if (FRobotOfflineCloudWrite* MutablePending = OfflineCloudWrites.Find(Key))
	{
		MutablePending->State = ESaveCloudSyncState::Reconciling;
		MutablePending->RequestId = RequestId;
		FRobotCloudSyncSnapshot State;
		State.State = ESaveCloudSyncState::Reconciling;
		State.RequestId = RequestId;
		State.RetryCount = MutablePending->RetryCount;
		State.Data = MutablePending->Data;
		PersistCloudSyncState(MutablePending->UserId, MutablePending->SlotName, State);
	}
	const FString UserRequestKey = Pending.UserId.ToString();
	FRobotCloudEnumerationRequest& Enumeration = PendingCloudEnumerationRequests.FindOrAdd(UserRequestKey).AddDefaulted_GetRef();
	Enumeration.UserId = Pending.UserId;
	Enumeration.SlotName = Pending.SlotName;
	Enumeration.Key = Key;
	Enumeration.RequestId = RequestId;
	UserCloud->EnumerateUserFiles(*Pending.UserId);
	if (UWorld* World = GetWorld())
	{
		const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
		FTimerHandle& Handle = CloudReconciliationTimeoutTimers.FindOrAdd(Key);
		World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, Key, RequestId]()
		{
			if (USaveGameSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->HandleCloudReconciliationTimeout(Key, RequestId);
			}
		}), FMath::Max(5.0f, USaveGameSetting::Get()->CloudOperationTimeoutSeconds), false);
	}
}

void USaveGameSubsystem::HandleCloudReconciliationTimeout(const FString& Key, const uint64 RequestId)
{
	const uint64* ActiveRequestId = ActiveCloudReconciliationRequestIds.Find(Key);
	if (!ActiveRequestId || *ActiveRequestId != RequestId)
	{
		return;
	}
	CloudReconciliationTimeoutTimers.Remove(Key);
	if (PendingCloudReconciliationReads.Remove(Key) > 0)
	{
		ActiveCloudReconciliationRequestIds.Remove(Key);
		AwaitingLateCloudReconciliationReads.Add(Key);
		FRobotOfflineCloudWrite* Pending = OfflineCloudWrites.Find(Key);
		if (!Pending)
		{
			return;
		}
		Pending->State = ESaveCloudSyncState::ReconcileTimeout;
		Pending->LastReadOutcome = ECloudReadOutcome::NetworkFailure;
		++Pending->RetryCount;
		Pending->NextRetryUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp()
			+ RobotSavePersistenceRules::GetBackoffSeconds(Pending->RetryCount);
		FRobotCloudSyncSnapshot State;
		State.State = Pending->State;
		State.LastReadOutcome = Pending->LastReadOutcome;
		State.RequestId = RequestId;
		State.RetryCount = Pending->RetryCount;
		State.NextRetryUnixSeconds = Pending->NextRetryUnixSeconds;
		State.Data = Pending->Data;
		PersistCloudSyncState(Pending->UserId, Pending->SlotName, State);
		UE_LOG(LogTemp, Warning, TEXT("待上传存档协调超时，已进入指数退避并等待迟到回调或人工解除：%s"), *Key);
	}
}

void USaveGameSubsystem::HandleCloudReconciliation(const FString& Key,
	const FUniqueNetIdRepl& UserId, const FString& SlotName, const ECloudReadOutcome ReadOutcome,
	const FRobotSaveCandidate& CloudCandidate, const uint64 RequestId)
{
	FRobotOfflineCloudWrite* Pending = OfflineCloudWrites.Find(Key);
	if (!Pending || Pending->RequestId != RequestId)
	{
		return;
	}
	Pending->LastReadOutcome = ReadOutcome;
	if (ReadOutcome == ECloudReadOutcome::NotFound)
	{
		Pending->State = ESaveCloudSyncState::Uploading;
		Pending->RetryCount = 0;
		Pending->NextRetryUnixSeconds = 0;
		UnreconciledCloudWriteKeys.Remove(Key);
		FRobotCloudSyncSnapshot State;
		State.State = ESaveCloudSyncState::Uploading;
		State.LastReadOutcome = ReadOutcome;
		State.RequestId = RequestId;
		State.Data = Pending->Data;
		PersistCloudSyncState(UserId, SlotName, State);
		FlushOfflineCloudWrites();
		return;
	}
	if (ReadOutcome != ECloudReadOutcome::Success || !CloudCandidate.IsValid()
		|| !IsExpectedSaveClass(CloudCandidate.SaveGame))
	{
		Pending->State = ESaveCloudSyncState::BackoffRetry;
		++Pending->RetryCount;
		Pending->NextRetryUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp()
			+ RobotSavePersistenceRules::GetBackoffSeconds(Pending->RetryCount);
		FRobotCloudSyncSnapshot State;
		State.State = Pending->State;
		State.LastReadOutcome = ReadOutcome;
		State.RequestId = RequestId;
		State.RetryCount = Pending->RetryCount;
		State.NextRetryUnixSeconds = Pending->NextRetryUnixSeconds;
		State.Data = Pending->Data;
		PersistCloudSyncState(UserId, SlotName, State);
		UE_LOG(LogTemp, Warning, TEXT("待上传存档云端读取失败，已进入退避重试：%s"), *Key);
		return;
	}
	const FRobotSaveCandidate PendingCandidate = ParseSaveData(Pending->Data);
	if (!PendingCandidate.bValid || !IsExpectedSaveClass(PendingCandidate.SaveGame))
	{
		return;
	}
	const int64 BaseRevision = PendingCandidate.SaveGame->CloudBaseRevision;
	const bool bSameRevisionDifferentContent = CloudCandidate.Revision == PendingCandidate.Revision
		&& !RobotSavePersistenceRules::AreBranchesIdentical(
			CloudCandidate.SerializedData, PendingCandidate.SerializedData);
	if (CloudCandidate.Revision == PendingCandidate.Revision
		&& CloudCandidate.SerializedData == PendingCandidate.SerializedData)
	{
		FRobotCloudSyncSnapshot IdleState;
		IdleState.State = ESaveCloudSyncState::Idle;
		IdleState.LastReadOutcome = ECloudReadOutcome::Success;
		IdleState.RequestId = RequestId;
		if (!PersistCloudSyncState(UserId, SlotName, IdleState))
		{
			return;
		}
		if (!RemovePersistedOfflineCloudWrite(UserId, SlotName))
		{
			return;
		}
		UnreconciledCloudWriteKeys.Remove(Key);
		PendingStartupCloudData.Remove(Key);
		OfflineCloudWrites.Remove(Key);
		RemoveCloudSyncState(UserId, SlotName);
		CommitCloudBaseRevision(Key, CloudCandidate.Revision);
		return;
	}
	const bool bLocalChanged = PendingCandidate.Revision != BaseRevision;
	const bool bCloudChanged = CloudCandidate.Revision != BaseRevision;
	if (!bSameRevisionDifferentContent && !bLocalChanged && !bCloudChanged)
	{
		FRobotCloudSyncSnapshot IdleState;
		IdleState.State = ESaveCloudSyncState::Idle;
		IdleState.LastReadOutcome = ECloudReadOutcome::Success;
		IdleState.RequestId = RequestId;
		if (!PersistCloudSyncState(UserId, SlotName, IdleState)
			|| !RemovePersistedOfflineCloudWrite(UserId, SlotName))
		{
			return;
		}
		UnreconciledCloudWriteKeys.Remove(Key);
		PendingStartupCloudData.Remove(Key);
		OfflineCloudWrites.Remove(Key);
		RemoveCloudSyncState(UserId, SlotName);
		return;
	}
	if (!bSameRevisionDifferentContent && !bCloudChanged && bLocalChanged)
	{
		Pending->State = ESaveCloudSyncState::Uploading;
		Pending->NextRetryUnixSeconds = 0;
		FRobotCloudSyncSnapshot UploadState;
		UploadState.State = ESaveCloudSyncState::Uploading;
		UploadState.LastReadOutcome = ECloudReadOutcome::Success;
		UploadState.RequestId = RequestId;
		UploadState.Data = Pending->Data;
		PersistCloudSyncState(UserId, SlotName, UploadState);
		UnreconciledCloudWriteKeys.Remove(Key);
		PendingStartupCloudData.Remove(Key);
		if (CanUseCloudForUser(UserId))
		{
			FlushOfflineCloudWrites();
		}
		return;
	}
	if (!bSameRevisionDifferentContent && bCloudChanged && !bLocalChanged)
	{
		// 仅云端变化：使用统一的临时物化流程，不直接覆盖 main。
		UnreconciledCloudWriteKeys.Remove(Key);
		PendingStartupCloudData.Remove(Key);
		MaterializeCloudCandidate(UserId, SlotName, Key, CloudCandidate.SerializedData, true);
		return;
	}

	// 本地和云端都偏离同一 base：保留云分支并暂停该槽位上传，等待玩家选择。
	const FString ConflictPath = GetSavePath(SlotName, UserId)
		+ TEXT(".cloudconflict-") + FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"))
		+ TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString ConflictId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const bool bArchiveSucceeded = ArchiveConflictBranch(ConflictPath, CloudCandidate.SerializedData, ConflictId);
	if (!bArchiveSucceeded)
	{
		UE_LOG(LogTemp, Error, TEXT("云冲突分支归档失败，保留待上传日志和内存分支：%s"), *Key);
	}
	PendingCloudConflictData.Add(Key, CloudCandidate.SerializedData);
	UnreconciledCloudWriteKeys.Remove(Key);
	PendingStartupCloudData.Remove(Key);
	Pending->State = ESaveCloudSyncState::ConflictPending;
	FRobotCloudSyncSnapshot ConflictState;
	ConflictState.State = ESaveCloudSyncState::ConflictPending;
	ConflictState.LastReadOutcome = ECloudReadOutcome::Success;
	ConflictState.RequestId = RequestId;
	ConflictState.Data = Pending->Data;
	ConflictState.SecondaryData = CloudCandidate.SerializedData;
	PersistCloudSyncState(UserId, SlotName, ConflictState);
	UE_LOG(LogTemp, Error, TEXT("待上传日志与云端都已变化，已转为人工冲突：%s"), *Key);
	NotifySaveRecovery(UserId, TEXT("Save.CloudConflict"),
		NSLOCTEXT("RobotPrompt", "SaveCloudConflictReconciled",
			"检测到本机和云端都有不同进度，当前继续使用本机并暂停云同步，请选择保留的版本。"));
}

bool USaveGameSubsystem::LoadPersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId,
	const FString& SlotName, TArray<uint8>& OutData)
{
	OutData.Reset();
	const FString Path = GetOfflineCloudWritePath(SlotName, UserId);
	const FString BackupPath = Path + TEXT(".bak");
	TArray<FString> CandidatePaths{Path, BackupPath, Path + TEXT(".tmp")};
	FRobotSaveCandidate BestCandidate;
	FString BestPath;
	for (const FString& CandidatePath : CandidatePaths)
	{
		TArray<uint8> CandidateData;
		if (!FFileHelper::LoadFileToArray(CandidateData, *CandidatePath))
		{
			continue;
		}
		const FRobotSaveCandidate Candidate = ParseSaveData(CandidateData);
		if (Candidate.bValid && Candidate.SaveGame && Candidate.SaveGame->IsA(GetSaveGameClass()))
		{
			if (!BestCandidate.bValid || IsCandidateNewer(Candidate, BestCandidate))
			{
				BestCandidate = Candidate;
				BestPath = CandidatePath;
			}
			else if (BestCandidate.Revision == Candidate.Revision
				&& !RobotSavePersistenceRules::AreBranchesIdentical(
					BestCandidate.SerializedData, Candidate.SerializedData))
			{
				const FString Key = GetUserIdSlotName(SlotName, UserId);
				const FString ConflictId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
				const bool bFirstArchived = ArchiveConflictBranch(BestPath,
					BestCandidate.SerializedData, ConflictId);
				const bool bSecondArchived = ArchiveConflictBranch(CandidatePath,
					Candidate.SerializedData, ConflictId);
				PendingCloudConflictData.Add(Key, Candidate.SerializedData);
				FRobotCloudSyncSnapshot ConflictState;
				ConflictState.State = ESaveCloudSyncState::ConflictPending;
				ConflictState.Data = BestCandidate.SerializedData;
				ConflictState.SecondaryData = Candidate.SerializedData;
				PersistCloudSyncState(UserId, SlotName, ConflictState);
				UE_LOG(LogTemp, Error,
					TEXT("cloudpending 同 revision 分歧，已%s隔离并进入 ConflictPending：%s"),
					bFirstArchived && bSecondArchived ? TEXT("完成") : TEXT("尝试"), *Key);
			}
			continue;
		}
		UE_LOG(LogTemp, Error, TEXT("忽略损坏或类型不匹配的云上传日志：%s"), *CandidatePath);
	}
	if (BestCandidate.bValid)
	{
		OutData = MoveTemp(BestCandidate.SerializedData);
		return true;
	}
	return false;
}

bool USaveGameSubsystem::PersistOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName,
	const TArray<uint8>& Data) const
{
	if (!UserId.IsValid() || SlotName.IsEmpty() || Data.IsEmpty())
	{
		return false;
	}
	const FString Path = GetOfflineCloudWritePath(SlotName, UserId);
	bool bRevisionConflict = false;
	return WriteLocalDataToPath(Path, Path + TEXT(".bak"), Data, 0, false, bRevisionConflict);
}

bool USaveGameSubsystem::RemovePersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId,
	const FString& SlotName) const
{
	const FString Path = GetOfflineCloudWritePath(SlotName, UserId);
	const FString BackupPath = Path + TEXT(".bak");
	TArray<FString> PathsToDelete{Path, BackupPath, Path + TEXT(".tmp")};
	IFileManager& FileManager = IFileManager::Get();
	bool bSucceeded = true;
	for (const FString& CandidatePath : PathsToDelete)
	{
		if (FileManager.FileExists(*CandidatePath) && !FileManager.Delete(*CandidatePath, false, true, true))
		{
			UE_LOG(LogTemp, Error, TEXT("云上传日志删除失败：%s"), *CandidatePath);
			bSucceeded = false;
		}
	}
	return bSucceeded;
}

void USaveGameSubsystem::FlushOfflineCloudWrites()
{
	TArray<FString> ReadyKeys;
	for (const TPair<FString, FRobotOfflineCloudWrite>& Pair : OfflineCloudWrites)
	{
		if (CanUseCloudForUser(Pair.Value.UserId) && !PendingCloudWrites.Contains(Pair.Key)
			&& !TimedOutCloudWriteKeys.Contains(Pair.Key)
			&& !PendingCloudConflictData.Contains(Pair.Key))
		{
			ReadyKeys.Add(Pair.Key);
		}
	}
	for (const FString& Key : ReadyKeys)
	{
		if (UnreconciledCloudWriteKeys.Contains(Key))
		{
			if (const FRobotOfflineCloudWrite* Pending = OfflineCloudWrites.Find(Key))
			{
				StartCloudReconciliation(Key, *Pending);
			}
			continue;
		}
		FRobotOfflineCloudWrite Pending;
		if (OfflineCloudWrites.RemoveAndCopyValue(Key, Pending))
		{
			QueueCloudWrite(Pending.UserId, Pending.SlotName, MoveTemp(Pending.Data), true,
				FRobotWriteSaveCallback());
		}
	}
	if (OfflineCloudWrites.IsEmpty())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(OfflineCloudRetryTimer);
		}
	}
}

bool USaveGameSubsystem::Server_ReleaseTimedOutCloudWrite(const FUniqueNetIdRepl& UserId,
	const FString& SlotName)
{
	if (!UserId.IsValid() || SlotName.IsEmpty())
	{
		return false;
	}
	const FString Key = GetUserIdSlotName(SlotName, UserId);
	if (TimedOutCloudWriteKeys.Remove(Key) == 0)
	{
		return false;
	}
	UE_LOG(LogTemp, Warning, TEXT("已人工解除云存档超时隔离并安排重试：%s"), *Key);
	FlushOfflineCloudWrites();
	return true;
}

bool USaveGameSubsystem::Server_ReleaseTimedOutCloudReconciliation(const FUniqueNetIdRepl& UserId,
	const FString& SlotName)
{
	if (!UserId.IsValid() || SlotName.IsEmpty())
	{
		return false;
	}
	const FString Key = GetUserIdSlotName(SlotName, UserId);
	if (AwaitingLateCloudReconciliationReads.Remove(Key) > 0)
	{
		if (FRobotOfflineCloudWrite* Pending = OfflineCloudWrites.Find(Key))
		{
			Pending->State = ESaveCloudSyncState::Reconciling;
			Pending->NextRetryUnixSeconds = 0;
		}
		FlushOfflineCloudWrites();
		return true;
	}
	FRobotOfflineCloudWrite* Pending = OfflineCloudWrites.Find(Key);
	if (!Pending || (Pending->State != ESaveCloudSyncState::ReconcileTimeout
		&& Pending->State != ESaveCloudSyncState::BackoffRetry))
	{
		return false;
	}
	Pending->State = ESaveCloudSyncState::Reconciling;
	Pending->NextRetryUnixSeconds = 0;
	FRobotCloudSyncSnapshot State;
	State.State = Pending->State;
	State.LastReadOutcome = Pending->LastReadOutcome;
	State.RequestId = Pending->RequestId;
	State.RetryCount = Pending->RetryCount;
	State.Data = Pending->Data;
	PersistCloudSyncState(UserId, SlotName, State);
	FlushOfflineCloudWrites();
	return true;
}

bool USaveGameSubsystem::HasPendingCloudUpload(const FUniqueNetIdRepl& UserId, const FString& SlotName) const
{
	if (!UserId.IsValid())
	{
		return false;
	}
	const FString Key = GetUserIdSlotName(SlotName.IsEmpty() ? GetSlotName() : SlotName, UserId);
	return PendingCloudWrites.Contains(Key) || TimedOutCloudWriteKeys.Contains(Key)
		|| OfflineCloudWrites.Contains(Key) || PendingCloudConflictData.Contains(Key)
		|| UnreconciledCloudWriteKeys.Contains(Key);
}

void USaveGameSubsystem::CommitCloudBaseRevision(const FString& Key, const int64 CloudRevision)
{
	if (UBaseSaveGame* SaveGame = AllSaveGames.FindRef(Key);
		IsValid(SaveGame) && CloudRevision > SaveGame->CloudBaseRevision
		&& CloudRevision <= SaveGame->SaveRevision)
	{
		// 这里只更新内存基线，不单独制造一个“仅元数据变化”的新 revision。
		// 下一次真实业务保存会把基线一并写入；若此前崩溃，下一次相同云/本地内容比较可重新推导基线。
		SaveGame->CloudBaseRevision = CloudRevision;
	}
}

bool USaveGameSubsystem::Server_ResolveCloudConflict(const FUniqueNetIdRepl& UserId,
	const ERobotSaveConflictResolution RequestedResolution)
{
	const FString SlotName = GetSlotName();
	const FString Key = GetUserIdSlotName(SlotName, UserId);
	TArray<uint8>* CloudData = PendingCloudConflictData.Find(Key);
	if (!CloudData)
	{
		return false;
	}
	if (RequestedResolution == ERobotSaveConflictResolution::ContinueOffline)
	{
		return true;
	}
	if (RequestedResolution == ERobotSaveConflictResolution::KeepSpecific)
	{
		// 必须改用带 BranchId 的 C++ 入口，防止 UI 漏传分支时误清理冲突。
		return false;
	}
	ERobotSaveConflictResolution Resolution = RequestedResolution;
	if (RequestedResolution == ERobotSaveConflictResolution::Merge)
	{
		const FRobotSaveCandidate PrimaryCandidate = LoadLocalCandidate(UserId, SlotName);
		const FRobotSaveCandidate SecondaryCandidate = AssessSaveData(*CloudData);
		TArray<uint8> MergedData;
		if (!PrimaryCandidate.IsValid() || !SecondaryCandidate.IsValid()
			|| !MergeConflictCandidates(PrimaryCandidate, SecondaryCandidate, MergedData))
		{
			return false;
		}
		const FRobotSaveCandidate MergedCandidate = AssessSaveData(MergedData);
		if (!MergedCandidate.IsValid() || !IsExpectedSaveClass(MergedCandidate.SaveGame))
		{
			return false;
		}
		*CloudData = MoveTemp(MergedData);
		Resolution = ERobotSaveConflictResolution::KeepCloud;
	}
	if (RequestedResolution == ERobotSaveConflictResolution::KeepNewest)
	{
		const FRobotSaveCandidate LocalCandidate = LoadLocalCandidate(UserId, SlotName);
		const FRobotSaveCandidate OtherCandidate = AssessSaveData(*CloudData);
		if (!LocalCandidate.IsValid() || !OtherCandidate.IsValid()
			|| LocalCandidate.Revision == OtherCandidate.Revision)
		{
			return false;
		}
		Resolution = LocalCandidate.Revision > OtherCandidate.Revision
			? ERobotSaveConflictResolution::KeepLocal : ERobotSaveConflictResolution::KeepCloud;
	}
	if (Resolution == ERobotSaveConflictResolution::KeepLocal)
	{
		UBaseSaveGame* LocalSave = AllSaveGames.FindRef(Key);
		if (!IsValid(LocalSave))
		{
			return false;
		}
		// 先写后删：只有选择的本地分支再次成功落盘，才解除 ConflictPending。
		DirtySaveKeys.Add(Key);
		AuthorizedConflictResolutionWriteKeys.Add(Key);
		Server_SaveSaveGame(UserId, LocalSave,
			[this, UserId, SlotName, Key](const bool bSucceeded)
			{
				AuthorizedConflictResolutionWriteKeys.Remove(Key);
				if (!bSucceeded)
				{
					return;
				}
				const FRobotSaveCandidate SavedLocal = LoadLocalCandidate(UserId, SlotName);
				if (!SavedLocal.IsValid())
				{
					return;
				}
				FRobotCloudSyncSnapshot UploadState;
				UploadState.State = ESaveCloudSyncState::Reconciling;
				UploadState.Data = SavedLocal.SerializedData;
				PersistCloudSyncState(UserId, SlotName, UploadState);
				PendingCloudConflictData.Remove(Key);
				PendingSiblingConflictData.Remove(Key);
				PendingStartupCloudData.Remove(Key);
				RevisionConflictedSaveKeys.Remove(Key);
				CacheOfflineCloudWrite(UserId, SlotName, SavedLocal.SerializedData);
				if (CanUseCloudForUser(UserId))
				{
					FlushOfflineCloudWrites();
				}
			});
		return true;
	}

	const FRobotSaveCandidate CloudCandidate = ParseSaveData(*CloudData);
	if (!CloudCandidate.bValid || !IsExpectedSaveClass(CloudCandidate.SaveGame))
	{
		return false;
	}
	if (UBaseSaveGame* LocalSave = AllSaveGames.FindRef(Key))
	{
		RetiredSaveObjects.Add(LocalSave);
	}
	if (!QuarantineCorruptSave(UserId, SlotName))
	{
		// 无文件可归档时允许继续；有文件但归档失败时 QuarantineCorruptSave 会保留它，
		// 此处通过存在性检查拒绝清理冲突状态。
		const FString MainPath = GetSavePath(SlotName, UserId);
		if (IFileManager::Get().FileExists(*MainPath)
			|| IFileManager::Get().FileExists(*GetBackupSavePath(SlotName, UserId)))
		{
			return false;
		}
	}
	CloudCandidate.SaveGame->CloudBaseRevision = CloudCandidate.Revision;
	AllSaveGames.Add(Key, CloudCandidate.SaveGame);
	DirtySaveKeys.Add(Key);
	TArray<uint8> SelectedCloudData;
	if (!BuildSaveData(CloudCandidate.SaveGame, SelectedCloudData, false))
	{
		UE_LOG(LogTemp, Error, TEXT("保留云端分支时无法重新序列化最新 CloudBaseRevision，保留冲突状态：%s"), *Key);
		return false;
	}
	QueueLocalWrite(UserId, SlotName, MoveTemp(SelectedCloudData), 0,
		[this, UserId, SlotName, Key](const bool bSucceeded, const bool)
		{
			if (bSucceeded)
			{
				FRobotCloudSyncSnapshot IdleState;
				IdleState.State = ESaveCloudSyncState::Idle;
				PersistCloudSyncState(UserId, SlotName, IdleState);
				DirtySaveKeys.Remove(Key);
				PendingCloudConflictData.Remove(Key);
				PendingSiblingConflictData.Remove(Key);
				PendingStartupCloudData.Remove(Key);
				UnreconciledCloudWriteKeys.Remove(Key);
				RevisionConflictedSaveKeys.Remove(Key);
				OfflineCloudWrites.Remove(Key);
				RemovePersistedOfflineCloudWrite(UserId, SlotName);
				RemoveCloudSyncState(UserId, SlotName);
			}
		});
	return true;
}

bool USaveGameSubsystem::Server_ResolveSpecificConflictBranch(const FUniqueNetIdRepl& UserId,
	const FString& BranchId)
{
	if (BranchId.Equals(TEXT("Primary"), ESearchCase::IgnoreCase))
	{
		return Server_ResolveCloudConflict(UserId, ERobotSaveConflictResolution::KeepLocal);
	}
	if (BranchId.Equals(TEXT("Secondary"), ESearchCase::IgnoreCase))
	{
		return Server_ResolveCloudConflict(UserId, ERobotSaveConflictResolution::KeepCloud);
	}
	return false;
}

bool USaveGameSubsystem::MergeConflictCandidates(const FRobotSaveCandidate& Primary,
	const FRobotSaveCandidate& Secondary, TArray<uint8>& OutMergedData) const
{
	OutMergedData.Reset();
	return false;
}

void USaveGameSubsystem::ServerSaveGame(const FUniqueNetIdRepl& UserId)
{
	QueueDebouncedSave(UserId);
}

void USaveGameSubsystem::ServerSaveGame(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& OnSaveComplete)
{
	const FString Key = GetUserIdSlotName(GetSlotName(), UserId);
	if (FTimerHandle* TimerHandle = DebouncedSaveTimers.Find(Key))
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(*TimerHandle);
		}
		DebouncedSaveTimers.Remove(Key);
		DebouncedSaveUsers.Remove(Key);
	}
	if (UBaseSaveGame* SaveGame = AllSaveGames.FindRef(GetUserIdSlotName(GetSlotName(), UserId)))
	{
		Server_SaveSaveGame(UserId, SaveGame, OnSaveComplete);
		return;
	}
	if (OnSaveComplete)
	{
		OnSaveComplete(false);
	}
}

void USaveGameSubsystem::QueueDebouncedSave(const FUniqueNetIdRepl& UserId)
{
	if (bIsDeinitializing)
	{
		return;
	}
	UWorld* World = GetWorld();
	if (!World || SaveDebounceSeconds <= 0.0f)
	{
		ServerSaveGame(UserId, FRobotWriteSaveCallback());
		return;
	}
	const FString Key = GetUserIdSlotName(GetSlotName(), UserId);
	DebouncedSaveUsers.Add(Key, UserId);
	FTimerHandle& TimerHandle = DebouncedSaveTimers.FindOrAdd(Key);
	World->GetTimerManager().ClearTimer(TimerHandle);
	TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([WeakThis, UserId, Key]()
	{
		if (USaveGameSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->DebouncedSaveTimers.Remove(Key);
			Subsystem->DebouncedSaveUsers.Remove(Key);
			Subsystem->ServerSaveGame(UserId, FRobotWriteSaveCallback());
		}
	}), SaveDebounceSeconds, false);
}

FUniqueNetIdRepl USaveGameSubsystem::Client_GetPlatformUserId(const ULocalPlayer* LocalPlayer) const
{
	if (!LocalPlayer)
	{
		LocalPlayer = GetGameInstance() ? GetGameInstance()->GetFirstGamePlayer() : nullptr;
	}
	const int32 LocalUserNum = LocalPlayer ? FMath::Max(0, LocalPlayer->GetLocalPlayerIndex()) : 0;

	// 云存档显式绑定了身份源时，玩家 ID 必须优先来自同一个 OSS，避免 Steam/EOS/Null 混用。
	if (IOnlineSubsystem* CloudSubsystem = GetCloudSubsystem())
	{
		if (const IOnlineIdentityPtr Identity = CloudSubsystem->GetIdentityInterface())
		{
			if (const FUniqueNetIdPtr UserId = Identity->GetUniquePlayerId(LocalUserNum))
			{
				return FUniqueNetIdRepl(UserId);
			}
		}
	}
	if (!USaveGameSetting::Get()->CloudName.IsNone())
	{
		UE_LOG(LogTemp, Warning,
			TEXT("配置的云身份源 %s 尚未提供 LocalUser=%d 的有效 ID，拒绝回退到其他身份源。"),
			*USaveGameSetting::Get()->CloudName.ToString(), LocalUserNum);
		return FUniqueNetIdRepl();
	}

	// 单机模式的 RobotLocal 身份由 GameMode 写入 PlayerState，这里也应能够取得。
	if (LocalPlayer && LocalPlayer->PlayerController && LocalPlayer->PlayerController->PlayerState)
	{
		const FUniqueNetIdRepl PlayerStateId = LocalPlayer->PlayerController->PlayerState->GetUniqueId();
		if (PlayerStateId.IsValid())
		{
			return PlayerStateId;
		}
	}
	if (LocalPlayer)
	{
		const FUniqueNetIdRepl PreferredId = LocalPlayer->GetPreferredUniqueNetId();
		if (PreferredId.IsValid())
		{
			return PreferredId;
		}
	}
	if (IOnlineSubsystem* DefaultSubsystem = IOnlineSubsystem::Get())
	{
		const IOnlineIdentityPtr Identity = DefaultSubsystem->GetIdentityInterface();
		if (const FUniqueNetIdPtr UserId = Identity.IsValid() ? Identity->GetUniquePlayerId(LocalUserNum) : nullptr)
		{
			return FUniqueNetIdRepl(UserId);
		}
	}
	if (GetWorld() && GetWorld()->GetNetMode() == NM_Standalone)
	{
		const FString LocalUserName = FString::Printf(TEXT("LocalPlayer_%d"), LocalUserNum);
		const FUniqueNetIdPtr LocalUserId = FUniqueNetIdString::Create(
			LocalUserName, FName(TEXT("RobotLocal")));
		return FUniqueNetIdRepl(LocalUserId);
	}
	return FUniqueNetIdRepl();
}

IOnlineSubsystem* USaveGameSubsystem::GetCloudSubsystem() const
{
	const FName CloudName = USaveGameSetting::Get()->CloudName;
	return CloudName.IsNone() ? nullptr : IOnlineSubsystem::Get(CloudName);
}

TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> USaveGameSubsystem::GetCloudInterface() const
{
	if (IOnlineSubsystem* OnlineSubsystem = GetCloudSubsystem())
	{
		return OnlineSubsystem->GetUserCloudInterface();
	}
	return nullptr;
}

bool USaveGameSubsystem::IsCloudFileListed(const FUniqueNetId& UserId, const FString& FileName) const
{
	const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
	if (!UserCloud.IsValid())
	{
		return false;
	}
	TArray<FCloudFileHeader> Files;
	UserCloud->GetUserFileList(UserId, Files);
	return Files.ContainsByPredicate([&FileName](const FCloudFileHeader& Header)
	{
		return Header.FileName == FileName;
	});
}

ECloudReadOutcome USaveGameSubsystem::ClassifyCloudRead(const FUniqueNetId& UserId,
	const FString& FileName, const bool bCallbackSucceeded, const bool bContentsAvailable) const
{
	// OSS v1 回调没有错误码。只有此前成功枚举且列表明确不含文件时才由枚举回调
	// 产生 NotFound；此处读回调失败保守归为 NetworkFailure，绝不误放行覆盖云端。
	return RobotSavePersistenceRules::ClassifyCloudReadOutcome(bCallbackSucceeded,
		bContentsAvailable, IsCloudFileListed(UserId, FileName));
}

bool USaveGameSubsystem::CanUseCloudForUser(const FUniqueNetIdRepl& UserId) const
{
	if (!ShouldUseCloudForUser(UserId))
	{
		return false;
	}
	if (IOnlineSubsystem* OnlineSubsystem = GetCloudSubsystem())
	{
		const IOnlineIdentityPtr Identity = OnlineSubsystem->GetIdentityInterface();
		if (!Identity.IsValid() || !OnlineSubsystem->GetUserCloudInterface().IsValid())
		{
			return false;
		}
		if (const UGameInstance* GameInstance = GetGameInstance())
		{
			for (const ULocalPlayer* LocalPlayer : GameInstance->GetLocalPlayers())
			{
				const int32 LocalUserNum = LocalPlayer ? FMath::Max(0, LocalPlayer->GetLocalPlayerIndex()) : 0;
				const FUniqueNetIdPtr LocalUserId = Identity->GetUniquePlayerId(LocalUserNum);
				if (LocalUserId.IsValid() && RobotPlayerIdentity::Matches(FUniqueNetIdRepl(LocalUserId), UserId))
				{
					return true;
				}
			}
		}
		const FUniqueNetIdPtr PrimaryUserId = Identity->GetUniquePlayerId(0);
		return PrimaryUserId.IsValid()
			&& RobotPlayerIdentity::Matches(FUniqueNetIdRepl(PrimaryUserId), UserId);
	}
	return false;
}

bool USaveGameSubsystem::ShouldUseCloudForUser(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || USaveGameSetting::Get()->CloudName.IsNone() || !GetWorld())
	{
		return false;
	}
	const ENetMode NetMode = GetWorld()->GetNetMode();
	return NetMode == NM_Client || NetMode == NM_Standalone;
}

void USaveGameSubsystem::EnsureCloudDelegates()
{
	const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
	if (!UserCloud.IsValid())
	{
		return;
	}
	if (!OnLoadGameCompleteDelegateHandle.IsValid())
	{
		OnLoadGameCompleteDelegateHandle = UserCloud->AddOnReadUserFileCompleteDelegate_Handle(
			FOnReadUserFileCompleteDelegate::CreateUObject(this, &USaveGameSubsystem::OnLoadGameComplete));
	}
	if (!OnSaveGameCompleteDelegateHandle.IsValid())
	{
		OnSaveGameCompleteDelegateHandle = UserCloud->AddOnWriteUserFileCompleteDelegate_Handle(
			FOnWriteUserFileCompleteDelegate::CreateUObject(this, &USaveGameSubsystem::OnSaveGameComplete));
	}
	if (!OnEnumerateCloudFilesCompleteDelegateHandle.IsValid())
	{
		OnEnumerateCloudFilesCompleteDelegateHandle = UserCloud->AddOnEnumerateUserFilesCompleteDelegate_Handle(
			FOnEnumerateUserFilesCompleteDelegate::CreateUObject(this,
				&USaveGameSubsystem::OnEnumerateCloudFilesComplete));
	}
}

void USaveGameSubsystem::ClearCloudDelegates()
{
	const TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> UserCloud = GetCloudInterface();
	if (UserCloud.IsValid())
	{
		if (OnLoadGameCompleteDelegateHandle.IsValid())
		{
			UserCloud->ClearOnReadUserFileCompleteDelegate_Handle(OnLoadGameCompleteDelegateHandle);
		}
		if (OnSaveGameCompleteDelegateHandle.IsValid())
		{
			UserCloud->ClearOnWriteUserFileCompleteDelegate_Handle(OnSaveGameCompleteDelegateHandle);
		}
		if (OnEnumerateCloudFilesCompleteDelegateHandle.IsValid())
		{
			UserCloud->ClearOnEnumerateUserFilesCompleteDelegate_Handle(OnEnumerateCloudFilesCompleteDelegateHandle);
		}
	}
	OnLoadGameCompleteDelegateHandle.Reset();
	OnSaveGameCompleteDelegateHandle.Reset();
	OnEnumerateCloudFilesCompleteDelegateHandle.Reset();
}

FString USaveGameSubsystem::GetSavePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId, SlotName);
	if (!SaveId.IsValid())
	{
		return FString();
	}
	const FString UserFolder = GetSaveOwnerFolder(SaveId);
	const FString FileName = FPaths::MakeValidFileName(SaveId.SlotName) + TEXT(".sav");
	return FPaths::Combine(UFileUtils::GetUserDataSaveDir(), TEXT("Local"), UserFolder, FileName);
}

FString USaveGameSubsystem::GetBackupSavePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const
{
	return GetSavePath(SlotName, UserId) + TEXT(".bak");
}

FString USaveGameSubsystem::GetOfflineCloudWritePath(const FString& SlotName,
	const FUniqueNetIdRepl& UserId) const
{
	return GetSavePath(SlotName, UserId) + TEXT(".cloudpending");
}

FString USaveGameSubsystem::GetUserIdSlotName(const FString& SlotName, const FUniqueNetIdRepl& UserId) const
{
	return ResolveSaveId(UserId, SlotName).ToCacheKey();
}

FString USaveGameSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? RobotPlayerIdentity::MakeKey(UserId) : TEXT("LocalUser");
}

ERobotSaveScope USaveGameSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::Local;
}

FRobotSaveId USaveGameSubsystem::ResolveSaveId(const FUniqueNetIdRepl& UserId, const FString& SlotName) const
{
	FRobotSaveId SaveId;
	SaveId.Scope = GetSaveScope(UserId);
	SaveId.OwnerKey = GetSaveOwnerKey(UserId);
	SaveId.SlotName = SlotName.IsEmpty() ? GetSlotName() : SlotName;
	if (SaveId.OwnerKey.IsEmpty())
	{
		if (SaveId.Scope == ERobotSaveScope::Player && UserId.IsValid())
		{
			SaveId.OwnerKey = RobotPlayerIdentity::MakeKey(UserId);
		}
		else if (SaveId.Scope != ERobotSaveScope::World)
		{
			SaveId.OwnerKey = TEXT("LocalUser");
		}
	}
	if (SaveId.SlotName.IsEmpty())
	{
		SaveId.SlotName = TEXT("Default");
	}
	return SaveId;
}

FString USaveGameSubsystem::GetResolvedSavePath(const FUniqueNetIdRepl& UserId, const FString& SlotName) const
{
	return GetSavePath(SlotName.IsEmpty() ? GetSlotName() : SlotName, UserId);
}

FString USaveGameSubsystem::GetSaveOwnerFolder(const FRobotSaveId& SaveId)
{
	if (SaveId.Scope != ERobotSaveScope::Player)
	{
		return FPaths::MakeValidFileName(SaveId.OwnerKey);
	}

	// 玩家目录只展示身份来源，原始平台 ID 不进入文件名；完整键散列避免文件名清洗造成碰撞。
	int32 IdentitySeparator = INDEX_NONE;
	SaveId.OwnerKey.FindLastChar(TEXT(':'), IdentitySeparator);
	const FString IdentitySource = IdentitySeparator == INDEX_NONE
		? TEXT("Unknown") : FPaths::MakeValidFileName(SaveId.OwnerKey.Left(IdentitySeparator));
	const FString OwnerHash = FMD5::HashAnsiString(*SaveId.OwnerKey);
	return FString::Printf(TEXT("Player_%s_%s"), *IdentitySource, *OwnerHash);
}

FString USaveGameSubsystem::GetSlotName() const
{
	return TEXT("Default");
}

TSubclassOf<UBaseSaveGame> USaveGameSubsystem::GetSaveGameClass()
{
	return UBaseSaveGame::StaticClass();
}

void USaveGameSubsystem::InitSaveGame(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝初始化无效存档 ID：%s"), *SaveId.ToDebugString());
		return;
	}
	const FString MainPath = GetSavePath(SaveId.SlotName, UserId);
	const bool bHasExistingFiles = IFileManager::Get().FileExists(*MainPath)
		|| IFileManager::Get().FileExists(*GetBackupSavePath(SaveId.SlotName, UserId))
		|| IFileManager::Get().FileExists(*(MainPath + TEXT(".tmp")));
	CreateFreshSave(UserId, SaveId.SlotName, SaveId.ToCacheKey(), bHasExistingFiles,
		bHasExistingFiles, TEXT("ExplicitInitialization"));
}

void USaveGameSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
}
