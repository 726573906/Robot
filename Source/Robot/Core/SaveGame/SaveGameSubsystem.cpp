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
#include "Interfaces/OnlineIdentityInterface.h"
#include "Interfaces/OnlineUserCloudInterface.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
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
	constexpr uint16 RobotSaveEnvelopeVersion = 1;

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
		for (TPair<FString, FTimerHandle>& Pair : CloudTimeoutReleaseTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
	}
	DebouncedSaveTimers.Empty();
	CloudReadTimeoutTimers.Empty();
	CloudWriteTimeoutTimers.Empty();
	CloudTimeoutReleaseTimers.Empty();
	// 关闭时本地写入可能仍在线程池中；必须通知业务，避免事务状态停留在中间态。
	for (TPair<FString, FRobotPendingLocalWrites>& Pair : PendingLocalWrites)
	{
		for (FRobotLocalWriteRequest& Request : Pair.Value.Requests)
		{
			if (Request.Completion)
			{
				Request.Completion(false, false);
			}
		}
	}
	PendingLocalWrites.Empty();
	OfflineCloudWrites.Empty();
	TimedOutCloudWriteKeys.Empty();
	RevisionConflictedSaveKeys.Empty();
	ClearCloudDelegates();
	for (TPair<FString, TArray<FRobotLoadSaveCallback>>& Pair : LoadHandlers)
	{
		for (FRobotLoadSaveCallback& Callback : Pair.Value)
		{
			if (Callback)
			{
				Callback(false, nullptr);
			}
		}
	}
	for (TPair<FString, TArray<FRobotLoadSaveDetailedCallback>>& Pair : DetailedLoadHandlers)
	{
		for (FRobotLoadSaveDetailedCallback& Callback : Pair.Value)
		{
			if (Callback)
			{
				Callback(false, false, nullptr);
			}
		}
	}
	for (TPair<FString, FRobotPendingCloudWrite>& Pair : PendingCloudWrites)
	{
		for (FRobotWriteSaveCallback& Callback : Pair.Value.ActiveCallbacks)
		{
			if (Callback)
			{
				Callback(Pair.Value.bActiveLocalBackupSucceeded);
			}
		}
		for (FRobotWriteSaveCallback& Callback : Pair.Value.QueuedCallbacks)
		{
			if (Callback)
			{
				Callback(Pair.Value.bQueuedLocalBackupSucceeded);
			}
		}
	}
	LoadHandlers.Empty();
	DetailedLoadHandlers.Empty();
	PendingCloudWrites.Empty();
	AllSaveGames.Empty();
	Super::Deinitialize();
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
	if (RevisionConflictedSaveKeys.Remove(Key) > 0)
	{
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

	TArray<FRobotLoadSaveDetailedCallback>& Callbacks = DetailedLoadHandlers.FindOrAdd(Key);
	if (Callback)
	{
		Callbacks.Add(MoveTemp(Callback));
	}
	if (Callbacks.Num() > 1)
	{
		return;
	}

	TArray<uint8> PersistedCloudData;
	const FString PersistedCloudPath = GetOfflineCloudWritePath(SlotName, UserId);
	const FString PreviousPersistedCloudPath = UserId.IsValid()
		? GetPreviousPlayerSavePath(SlotName, UserId) + TEXT(".cloudpending") : FString();
	const bool bHasPersistedCloudWrite = IFileManager::Get().FileExists(*PersistedCloudPath)
		|| IFileManager::Get().FileExists(*(PersistedCloudPath + TEXT(".bak")))
		|| (!PreviousPersistedCloudPath.IsEmpty()
			&& (IFileManager::Get().FileExists(*PreviousPersistedCloudPath)
				|| IFileManager::Get().FileExists(*(PreviousPersistedCloudPath + TEXT(".bak")))));
	if (LoadPersistedOfflineCloudWrite(UserId, SlotName, PersistedCloudData))
	{
		// 断网期间本地数据尚未确认上传时，禁止旧云副本覆盖本地。若本地比上传日志更新，
		// 以本地为新的待上传内容；否则用完整上传日志修复可能缺失的本地副本。
		const FRobotSaveCandidate PendingCandidate = ParseSaveData(PersistedCloudData);
		const FRobotSaveCandidate LocalCandidate = LoadLocalCandidate(UserId, SlotName);
		if (LocalCandidate.bValid && IsCandidateNewer(LocalCandidate, PendingCandidate))
		{
			PersistedCloudData = LocalCandidate.SerializedData;
		}
		else if (PendingCandidate.bValid)
		{
			bool bRevisionConflict = false;
			WriteLocalDataToPath(GetSavePath(SlotName, UserId), GetBackupSavePath(SlotName, UserId),
				PersistedCloudData, 0, false, bRevisionConflict);
		}
		CacheOfflineCloudWrite(UserId, SlotName, PersistedCloudData);
		if (CanUseCloudForUser(UserId))
		{
			FlushOfflineCloudWrites();
		}
		LoadLocalSave(UserId, SlotName, Key, nullptr, true);
		return;
	}
	if (bHasPersistedCloudWrite)
	{
		// 待上传标记存在但内容损坏时，云端版本可能落后。此时宁可只读取本地，也不能让旧云存档覆盖本地。
		UE_LOG(LogTemp, Error, TEXT("云上传日志损坏，已阻止云端覆盖本地存档：%s"), *Key);
		LoadLocalSave(UserId, SlotName, Key, nullptr, true);
		return;
	}

	if (CanUseCloudForUser(UserId))
	{
		// 明确业务规则：登录时云端优先。云端下载成功后覆盖本地，再从本地文件读取使用。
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
						UE_LOG(LogTemp, Warning, TEXT("云存档读取超时，回退本地存档：%s"), *Key);
						Subsystem->LoadLocalSave(UserId, SlotName, Key);
					}), FMath::Max(5.0f, USaveGameSetting::Get()->CloudOperationTimeoutSeconds), false);
			}
			return;
		}
	}
	LoadLocalSave(UserId, SlotName, Key);
}

void USaveGameSubsystem::OnLoadGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName)
{
	const FUniqueNetIdRepl UserIdRepl = UserId;
	const FString Key = GetUserIdSlotName(FileName, UserIdRepl);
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

void USaveGameSubsystem::LoadLocalSave(const FUniqueNetIdRepl& UserId, const FString& SlotName, const FString& Key,
	const FRobotSaveCandidate* CloudCandidate, const bool bCloudFileFound)
{
	FRobotSaveCandidate LocalCandidate = LoadLocalCandidate(UserId, SlotName);
	FRobotSaveCandidate LocalAfterCloud;
	const FRobotSaveCandidate* SelectedCandidate = nullptr;
	if (CloudCandidate && CloudCandidate->bValid)
	{
		bool bRevisionConflict = false;
		if (WriteLocalDataToPath(GetSavePath(SlotName, UserId), GetBackupSavePath(SlotName, UserId),
			CloudCandidate->SerializedData, 0, false, bRevisionConflict))
		{
			LocalAfterCloud = LoadLocalCandidate(UserId, SlotName);
			if (LocalAfterCloud.bValid)
			{
				SelectedCandidate = &LocalAfterCloud;
			}
		}
		// 覆盖本地失败时不直接使用内存里的云数据，确保运行时始终从已落盘的本地副本加载。
	}
	else if (LocalCandidate.bValid)
	{
		SelectedCandidate = &LocalCandidate;
	}
	const bool bLocalFileFound = IFileManager::Get().FileExists(*GetSavePath(SlotName, UserId))
		|| IFileManager::Get().FileExists(*GetBackupSavePath(SlotName, UserId));
	const bool bSaveNotFound = !bLocalFileFound && !bCloudFileFound;
	FinishLoad(Key, SelectedCandidate != nullptr, bSaveNotFound,
		SelectedCandidate ? SelectedCandidate->SaveGame : nullptr);
}

bool USaveGameSubsystem::BuildSaveData(UBaseSaveGame* SaveGame, TArray<uint8>& OutData) const
{
	OutData.Reset();
	if (!IsValid(SaveGame) || SaveGame->SchemaVersion <= 0
		|| SaveGame->SchemaVersion > UBaseSaveGame::CurrentSchemaVersion || SaveGame->SaveRevision == MAX_int64)
	{
		return false;
	}
	if (!SaveGame->ValidateSaveData())
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝保存未通过业务校验的数据：Class=%s"), *GetNameSafe(SaveGame->GetClass()));
		return false;
	}

	++SaveGame->SaveRevision;
	SaveGame->SavedAtUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
	TArray<uint8> Payload;
	if (!UGameplayStatics::SaveGameToMemory(SaveGame, Payload) || Payload.IsEmpty() || Payload.Num() > MAX_int32)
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
	if (Data.IsEmpty())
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
		if (UBaseSaveGame* LegacySave = Cast<UBaseSaveGame>(UGameplayStatics::LoadGameFromMemory(Data)))
		{
			if (LegacySave->SchemaVersion > 0 && LegacySave->SchemaVersion <= UBaseSaveGame::CurrentSchemaVersion
				&& MigrateAndValidateSave(LegacySave))
			{
				Candidate.SaveGame = LegacySave;
				Candidate.SerializedData = Data;
				Candidate.Revision = FMath::Max<int64>(0, LegacySave->SaveRevision);
				Candidate.SavedAtUnixSeconds = FMath::Max<int64>(0, LegacySave->SavedAtUnixSeconds);
				Candidate.bValid = true;
				Candidate.bLegacyFormat = true;
			}
		}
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
	if (!SaveGame || SaveGame->SchemaVersion <= 0 || SaveGame->SchemaVersion > UBaseSaveGame::CurrentSchemaVersion
		|| SaveGame->SaveRevision != Revision || SaveGame->SavedAtUnixSeconds != SavedAt)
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
	Candidate.bValid = true;
	return Candidate;
}

bool USaveGameSubsystem::MigrateAndValidateSave(UBaseSaveGame* SaveGame) const
{
	if (!IsValid(SaveGame) || SaveGame->SchemaVersion <= 0
		|| SaveGame->SchemaVersion > UBaseSaveGame::CurrentSchemaVersion)
	{
		return false;
	}
	while (SaveGame->SchemaVersion < UBaseSaveGame::CurrentSchemaVersion)
	{
		const int32 FromVersion = SaveGame->SchemaVersion;
		if (!SaveGame->MigrateFromSchemaVersion(FromVersion) || SaveGame->SchemaVersion != FromVersion)
		{
			UE_LOG(LogTemp, Error, TEXT("存档迁移失败：Class=%s FromVersion=%d"),
				*GetNameSafe(SaveGame->GetClass()), FromVersion);
			return false;
		}
		SaveGame->SchemaVersion = FromVersion + 1;
	}
	return SaveGame->ValidateSaveData();
}

FRobotSaveCandidate USaveGameSubsystem::LoadLocalCandidate(const FUniqueNetIdRepl& UserId, const FString& SlotName) const
{
	TArray<uint8> FileData;
	if (FFileHelper::LoadFileToArray(FileData, *GetSavePath(SlotName, UserId)))
	{
		FRobotSaveCandidate Candidate = ParseSaveData(FileData);
		if (Candidate.bValid)
		{
			return Candidate;
		}
	}

	FileData.Reset();
	if (FFileHelper::LoadFileToArray(FileData, *GetBackupSavePath(SlotName, UserId)))
	{
		FRobotSaveCandidate Candidate = ParseSaveData(FileData);
		if (Candidate.bValid)
		{
			return Candidate;
		}
	}

	// 兼容升级前仅使用 UserId.ToString() 的玩家目录。读取成功后，下一次保存会自动写入新目录。
	if (UserId.IsValid())
	{
		const FString PreviousPath = GetPreviousPlayerSavePath(SlotName, UserId);
		const TArray<FString> PreviousCandidatePaths{PreviousPath, PreviousPath + TEXT(".bak")};
		for (const FString& CandidatePath : PreviousCandidatePaths)
		{
			FileData.Reset();
			if (FFileHelper::LoadFileToArray(FileData, *CandidatePath))
			{
				FRobotSaveCandidate Candidate = ParseSaveData(FileData);
				if (Candidate.bValid)
				{
					UE_LOG(LogTemp, Log, TEXT("已读取旧玩家身份目录中的存档，将在下次保存时迁移：%s"), *CandidatePath);
					return Candidate;
				}
			}
		}
	}

	if (!UserId.IsValid() && GetSaveOwnerKey(UserId) == TEXT("LocalUser"))
	{
		FileData.Reset();
		if (FFileHelper::LoadFileToArray(FileData, *GetLegacySavePath(SlotName)))
		{
			return ParseSaveData(FileData);
		}
	}
	return FRobotSaveCandidate();
}

bool USaveGameSubsystem::IsCandidateNewer(const FRobotSaveCandidate& Candidate, const FRobotSaveCandidate& Other)
{
	return Candidate.Revision > Other.Revision
		|| (Candidate.Revision == Other.Revision && Candidate.SavedAtUnixSeconds > Other.SavedAtUnixSeconds);
}

void USaveGameSubsystem::FinishLoad(const FString& Key, bool bWasSuccessful,
	const bool bSaveNotFound, UBaseSaveGame* SaveGame)
{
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

bool USaveGameSubsystem::EnsureSaveGameAfterLoad(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded, const bool bSaveNotFound)
{
	if (bSucceeded)
	{
		return true;
	}
	// 统一策略：文件存在但损坏时先隔离保留原文件，再建立空存档让流程继续，避免卡死。
	if (!bSaveNotFound)
	{
		QuarantineCorruptSave(UserId);
		UE_LOG(LogTemp, Error, TEXT("存档加载失败且文件存在，已隔离损坏文件并从空存档继续：%s"),
			*ResolveSaveId(UserId).ToDebugString());
	}
	InitSaveGame(UserId);
	return GetSaveGame<UBaseSaveGame>(UserId) != nullptr;
}

bool USaveGameSubsystem::QuarantineCorruptSave(const FUniqueNetIdRepl& UserId, const FString& SlotName)
{
	const FString ResolvedSlot = SlotName.IsEmpty() ? GetSlotName() : SlotName;
	const FRobotSaveId SaveId = ResolveSaveId(UserId, ResolvedSlot);
	if (!SaveId.IsValid())
	{
		return false;
	}
	const FString Stamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));
	int32 MovedCount = 0;
	const auto MoveAside = [&MovedCount, &Stamp](const FString& Path)
	{
		if (!IFileManager::Get().FileExists(*Path))
		{
			return;
		}
		const FString QuarantinePath = Path + TEXT(".corrupt-") + Stamp;
		if (IFileManager::Get().Move(*QuarantinePath, *Path, true, true))
		{
			++MovedCount;
		}
	};
	MoveAside(GetSavePath(ResolvedSlot, UserId));
	MoveAside(GetBackupSavePath(ResolvedSlot, UserId));
	if (MovedCount > 0)
	{
		AllSaveGames.Remove(SaveId.ToCacheKey());
		RevisionConflictedSaveKeys.Remove(SaveId.ToCacheKey());
		UE_LOG(LogTemp, Error, TEXT("已隔离损坏存档，避免空存档覆盖原文件：%s"), *SaveId.ToDebugString());
	}
	return MovedCount > 0;
}

void USaveGameSubsystem::Server_SaveSaveGame(const FUniqueNetIdRepl& UserId, UBaseSaveGame* InSaveGame, const FRobotWriteSaveCallback& OnSaveComplete)
{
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
	if (RevisionConflictedSaveKeys.Contains(SaveKey))
	{
		UE_LOG(LogTemp, Error, TEXT("存档存在外部新版本，当前实例停止写入直至重新加载：%s"), *SaveKey);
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
		if (OnSaveComplete)
		{
			OnSaveComplete(false);
		}
		return;
	}

	AllSaveGames.Add(SaveKey, InSaveGame);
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
				Subsystem->QueueCloudWrite(UserId, SlotName, MoveTemp(CloudData), true, OnSaveComplete);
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
	const int64 ExpectedBaseRevision, const bool bCheckRevision, bool& bOutRevisionConflict)
{
	bOutRevisionConflict = false;
	const FString MutexName = FString::Printf(TEXT("RobotSave_%08X"), GetTypeHash(Path.ToLower()));
	FSystemWideCriticalSection SystemWideLock(MutexName, FTimespan::FromSeconds(5));
	if (!SystemWideLock.IsValid())
	{
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.MakeDirectory(*FPaths::GetPath(Path), true))
	{
		return false;
	}
	if (bCheckRevision && FileManager.FileExists(*Path))
	{
		TArray<uint8> ExistingData;
		if (FFileHelper::LoadFileToArray(ExistingData, *Path) && ExistingData.Num() >= 24)
		{
			FMemoryReader Reader(ExistingData, true);
			uint32 Magic = 0;
			uint16 EnvelopeVersion = 0;
			uint16 Reserved = 0;
			int64 ExistingRevision = 0;
			Reader << Magic;
			Reader << EnvelopeVersion;
			Reader << Reserved;
			Reader << ExistingRevision;
			if (!Reader.IsError() && Magic == RobotSaveMagic && EnvelopeVersion == RobotSaveEnvelopeVersion
				&& ExistingRevision > ExpectedBaseRevision)
			{
				bOutRevisionConflict = true;
				UE_LOG(LogTemp, Error, TEXT("拒绝覆盖更新的存档副本：%s（磁盘=%lld，当前基线=%lld）"),
					*Path, ExistingRevision, ExpectedBaseRevision);
				return false;
			}
		}
	}

	const FString TemporaryPath = Path + TEXT(".tmp");
	if (!FFileHelper::SaveArrayToFile(Data, *TemporaryPath))
	{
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

void USaveGameSubsystem::QueueLocalWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, TArray<uint8>&& Data,
	const int64 ExpectedBaseRevision, FRobotLocalWriteCallback Completion)
{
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
		if (bRevisionConflict)
		{
			RevisionConflictedSaveKeys.Add(Key);
		}
		PendingLocalWrites.Remove(Key);
	}
	else if (Pending->Requests.IsEmpty())
	{
		PendingLocalWrites.Remove(Key);
	}
	if (!bSucceeded)
	{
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
		return;
	}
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
	// 每次云写开始前都保存上传日志；只有平台明确回报成功后才删除，进程退出不会丢失待上传状态。
	if (!PersistOfflineCloudWrite(UserId, SlotName, Data))
	{
		UE_LOG(LogTemp, Error, TEXT("无法持久化云上传日志：%s"), *Key);
	}
	// 新数据总是覆盖同槽位旧的离线待上传数据。
	OfflineCloudWrites.Remove(Key);
	if (FRobotPendingCloudWrite* Pending = PendingCloudWrites.Find(Key))
	{
		Pending->QueuedData = MoveTemp(Data);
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
	}
}

void USaveGameSubsystem::OnSaveGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName)
{
	const FUniqueNetIdRepl UserIdRepl = UserId;
	const FString Key = GetUserIdSlotName(FileName, UserIdRepl);
	if (FTimerHandle* ReleaseHandle = CloudTimeoutReleaseTimers.Find(Key); ReleaseHandle && GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(*ReleaseHandle);
		CloudTimeoutReleaseTimers.Remove(Key);
	}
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
		OfflineCloudWrites.Remove(Key);
		RemovePersistedOfflineCloudWrite(Pending->UserId, Pending->SlotName);
	}

	TArray<FRobotWriteSaveCallback> CompletedCallbacks = MoveTemp(Pending->ActiveCallbacks);
	const bool bCompletedSuccessfully = bCloudSucceeded || Pending->bActiveLocalBackupSucceeded;
	const bool bStartQueuedWrite = Pending->bHasQueuedWrite;
	if (bStartQueuedWrite)
	{
		Pending->ActiveData = MoveTemp(Pending->QueuedData);
		Pending->ActiveCallbacks = MoveTemp(Pending->QueuedCallbacks);
		Pending->bActiveLocalBackupSucceeded = Pending->bQueuedLocalBackupSucceeded;
		Pending->CloudRetryCount = 0;
		Pending->MaxCloudRetries = FMath::Clamp(USaveGameSetting::Get()->CloudWriteRetryCount, 0, 10);
		Pending->bQueuedLocalBackupSucceeded = false;
		Pending->bHasQueuedWrite = false;
		// 活动写完成后仍有更新版本排队时，上传日志必须保持为更新版本。
		PersistOfflineCloudWrite(Pending->UserId, Pending->SlotName, Pending->ActiveData);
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
	ScheduleTimedOutCloudWriteRelease(Key);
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
	FRobotOfflineCloudWrite& Pending = OfflineCloudWrites.FindOrAdd(Key);
	Pending.UserId = UserId;
	Pending.SlotName = SlotName;
	Pending.Data = Data;
	if (!PersistOfflineCloudWrite(UserId, SlotName, Data))
	{
		UE_LOG(LogTemp, Error, TEXT("断网云存档上传日志写入失败：%s"), *Key);
	}
	if (UWorld* World = GetWorld(); World && !World->GetTimerManager().IsTimerActive(OfflineCloudRetryTimer))
	{
		World->GetTimerManager().SetTimer(OfflineCloudRetryTimer, this,
			&USaveGameSubsystem::FlushOfflineCloudWrites, 5.0f, true);
	}
}

bool USaveGameSubsystem::LoadPersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId,
	const FString& SlotName, TArray<uint8>& OutData)
{
	OutData.Reset();
	const FString Path = GetOfflineCloudWritePath(SlotName, UserId);
	const FString BackupPath = Path + TEXT(".bak");
	TArray<FString> CandidatePaths{Path, BackupPath};
	if (UserId.IsValid())
	{
		const FString PreviousPath = GetPreviousPlayerSavePath(SlotName, UserId) + TEXT(".cloudpending");
		CandidatePaths.Add(PreviousPath);
		CandidatePaths.Add(PreviousPath + TEXT(".bak"));
	}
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
			OutData = MoveTemp(CandidateData);
			return true;
		}
		UE_LOG(LogTemp, Error, TEXT("忽略损坏或类型不匹配的云上传日志：%s"), *CandidatePath);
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

void USaveGameSubsystem::RemovePersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId,
	const FString& SlotName) const
{
	const FString Path = GetOfflineCloudWritePath(SlotName, UserId);
	const FString BackupPath = Path + TEXT(".bak");
	TArray<FString> PathsToDelete{Path, BackupPath};
	if (UserId.IsValid())
	{
		const FString PreviousPath = GetPreviousPlayerSavePath(SlotName, UserId) + TEXT(".cloudpending");
		PathsToDelete.Add(PreviousPath);
		PathsToDelete.Add(PreviousPath + TEXT(".bak"));
	}
	IFileManager& FileManager = IFileManager::Get();
	for (const FString& CandidatePath : PathsToDelete)
	{
		if (FileManager.FileExists(*CandidatePath) && !FileManager.Delete(*CandidatePath, false, true, true))
		{
			UE_LOG(LogTemp, Error, TEXT("云上传日志删除失败：%s"), *CandidatePath);
		}
	}
}

void USaveGameSubsystem::FlushOfflineCloudWrites()
{
	TArray<FString> ReadyKeys;
	for (const TPair<FString, FRobotOfflineCloudWrite>& Pair : OfflineCloudWrites)
	{
		if (CanUseCloudForUser(Pair.Value.UserId) && !PendingCloudWrites.Contains(Pair.Key)
			&& !TimedOutCloudWriteKeys.Contains(Pair.Key))
		{
			ReadyKeys.Add(Pair.Key);
		}
	}
	for (const FString& Key : ReadyKeys)
	{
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
	if (FTimerHandle* ReleaseHandle = CloudTimeoutReleaseTimers.Find(Key); ReleaseHandle && GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(*ReleaseHandle);
		CloudTimeoutReleaseTimers.Remove(Key);
	}
	if (TimedOutCloudWriteKeys.Remove(Key) == 0)
	{
		return false;
	}
	UE_LOG(LogTemp, Warning, TEXT("已人工解除云存档超时隔离并安排重试：%s"), *Key);
	FlushOfflineCloudWrites();
	return true;
}

void USaveGameSubsystem::ScheduleTimedOutCloudWriteRelease(const FString& Key)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (FTimerHandle* Existing = CloudTimeoutReleaseTimers.Find(Key))
	{
		World->GetTimerManager().ClearTimer(*Existing);
	}
	// 平台长期不回调时自动解除隔离；此延迟远大于写入超时，避免旧回调误配到新请求。
	const float ReleaseDelay = FMath::Max(30.0f, USaveGameSetting::Get()->CloudOperationTimeoutSeconds * 2.0f);
	TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	FTimerHandle& ReleaseHandle = CloudTimeoutReleaseTimers.FindOrAdd(Key);
	World->GetTimerManager().SetTimer(ReleaseHandle, FTimerDelegate::CreateLambda([WeakThis, Key]()
	{
		if (USaveGameSubsystem* Subsystem = WeakThis.Get())
		{
			if (FTimerHandle* Handle = Subsystem->CloudTimeoutReleaseTimers.Find(Key); Handle && Subsystem->GetWorld())
			{
				Subsystem->GetWorld()->GetTimerManager().ClearTimer(*Handle);
				Subsystem->CloudTimeoutReleaseTimers.Remove(Key);
			}
			if (Subsystem->TimedOutCloudWriteKeys.Remove(Key) > 0)
			{
				UE_LOG(LogTemp, Warning, TEXT("云存档超时隔离自动解除并安排重试：%s"), *Key);
				Subsystem->FlushOfflineCloudWrites();
			}
		}
	}), ReleaseDelay, false);
}

bool USaveGameSubsystem::HasPendingCloudUpload(const FUniqueNetIdRepl& UserId, const FString& SlotName) const
{
	if (!UserId.IsValid())
	{
		return false;
	}
	const FString Key = GetUserIdSlotName(SlotName.IsEmpty() ? GetSlotName() : SlotName, UserId);
	return PendingCloudWrites.Contains(Key) || TimedOutCloudWriteKeys.Contains(Key)
		|| OfflineCloudWrites.Contains(Key);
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
	UWorld* World = GetWorld();
	if (!World || SaveDebounceSeconds <= 0.0f)
	{
		ServerSaveGame(UserId, FRobotWriteSaveCallback());
		return;
	}
	const FString Key = GetUserIdSlotName(GetSlotName(), UserId);
	FTimerHandle& TimerHandle = DebouncedSaveTimers.FindOrAdd(Key);
	World->GetTimerManager().ClearTimer(TimerHandle);
	TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateLambda([WeakThis, UserId, Key]()
	{
		if (USaveGameSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->DebouncedSaveTimers.Remove(Key);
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
	}
	OnLoadGameCompleteDelegateHandle.Reset();
	OnSaveGameCompleteDelegateHandle.Reset();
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

FString USaveGameSubsystem::GetPreviousPlayerSavePath(const FString& SlotName,
	const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid())
	{
		return FString();
	}
	const FString UserFolder = FPaths::MakeValidFileName(UserId.ToString());
	const FString FileName = FPaths::MakeValidFileName(SlotName.IsEmpty() ? TEXT("Default") : SlotName) + TEXT(".sav");
	return FPaths::Combine(UFileUtils::GetUserDataSaveDir(), TEXT("Local"), UserFolder, FileName);
}

FString USaveGameSubsystem::GetLegacySavePath(const FString& SlotName) const
{
	return FPaths::Combine(UFileUtils::GetUserDataSaveDir(), TEXT("Local"), SlotName);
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
	// 统一策略：任何创建空存档的路径都先隔离该槽位旧文件，避免损坏数据被静默覆盖。
	// 首次运行时文件不存在，QuarantineCorruptSave 会直接返回 false，不改变行为。
	QuarantineCorruptSave(UserId);
	UBaseSaveGame* SaveGame = NewObject<UBaseSaveGame>(this, GetSaveGameClass());
	AllSaveGames.Add(SaveId.ToCacheKey(), SaveGame);
}

void USaveGameSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
}
