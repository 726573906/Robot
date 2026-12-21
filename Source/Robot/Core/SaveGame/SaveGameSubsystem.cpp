// Copyright Robot Project. All Rights Reserved.

#include "SaveGameSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/DateTime.h"
#include "HAL/PlatformMisc.h"
#include "OnlineSubsystemTypes.h"
#include "PlatformFeatures.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "SaveGameSystem.h"
#include "TimerManager.h"
#include "UObject/UObjectGlobals.h"

/*
 * 存档流程总注释（本文件是唯一平台槽位入口）：
 *
 * 读取：每个逻辑存档只有 Main 正式槽。只允许在登录/世界初始化期间读取一次；成功后
 * 以内存 UObject 为唯一工作副本，运行期不再从磁盘动态加载。Main 返回的对象必须通过
 * ExpectedClass、版本迁移、业务 ValidateSaveData 和完整 IntegrityHash 校验。明确不存在才
 * 创建默认档；存在但损坏/未来版本/读取失败则进入“创建新档或返回”决定，不静默覆盖。
 *
 * 保存：复制内存工作对象形成不可变快照，推进 Revision 并刷新 Hash，然后使用 UE 原生
 * AsyncSaveGameToSlot 写入同一个 Main。平台返回成功且快照完整性已通过后提交快照元数据；
 * 失败只保留 Changed 状态和内存数据，等待下一次统一保存或显式保存再次尝试。保存期间
 * 产生的新变化由变更序号保留，旧快照成功回调不能把它清除。运行时不再为了验证写入而
 * 动态读盘，避免重新反序列化覆盖内存工作副本。
 *
 * 多玩家：所有逻辑 Scope/Owner/Slot 参与稳定 Hash，平台 UserIndex 固定为 0，避免服务器
 * 多玩家在同一个本地平台用户下相互覆盖。每个 Key 独立状态机，Generation/RequestId
 * 让重连、登出、超时后的迟到回调失效。Native SaveGame 不提供跨平台 rename 原始文件能力，
 * 所以 PreserveCorruptSaveForRecovery 只保留原槽并记录日志，不假装完成物理隔离，也绝不删除现场。
 */

DEFINE_LOG_CATEGORY(LogRobotSaveGame);

namespace
{
	constexpr int32 RobotSaveUserIndex = 0;
	constexpr int32 RobotMaximumSaveBytes = 64 * 1024 * 1024;
	constexpr float RobotOperationTimeoutSeconds = 15.0f;
	constexpr float RobotRecoveryDecisionTimeoutSeconds = 45.0f;
	constexpr float RobotRecoveryLifecycleTimeoutSeconds = 60.0f;

	TSet<TWeakObjectPtr<USaveGameSubsystem>> RegisteredSaveSubsystems;

	const TCHAR* GetSaveScopeName(const ERobotSaveScope Scope)
	{
		switch (Scope)
		{
		case ERobotSaveScope::Player: return TEXT("Player");
		case ERobotSaveScope::World: return TEXT("World");
		default: return TEXT("Local");
		}
	}

	int32 GetSaveRuntimeStatePriority(const ERobotSaveRuntimeState State)
	{
		switch (State)
		{
		case ERobotSaveRuntimeState::RecoverySaving: return 120;
		case ERobotSaveRuntimeState::RecoveryPending: return 110;
		case ERobotSaveRuntimeState::AwaitingRecoveryDecision: return 100;
		case ERobotSaveRuntimeState::Loading: return 90;
		case ERobotSaveRuntimeState::Saving: return 80;
		case ERobotSaveRuntimeState::ChangedWhileSaving: return 75;
		case ERobotSaveRuntimeState::SaveFailed: return 70;
		case ERobotSaveRuntimeState::LoadFailed: return 65;
		case ERobotSaveRuntimeState::ReadOnly: return 60;
		case ERobotSaveRuntimeState::Changed: return 50;
		case ERobotSaveRuntimeState::Loaded: return 20;
		case ERobotSaveRuntimeState::SaveSucceeded: return 20;
		case ERobotSaveRuntimeState::Unloaded: return 0;
		default: return 0;
		}
	}
}

bool FRobotSaveId::IsValid() const
{
	return !OwnerKey.IsEmpty() && !SlotName.IsEmpty();
}

FString FRobotSaveId::ToCacheKey() const
{
	if (!IsValid()) return FString();
	return FString::Printf(TEXT("%d:%d:%s:%d:%s"), static_cast<uint8>(Scope), OwnerKey.Len(), *OwnerKey,
		SlotName.Len(), *SlotName);
}

FString FRobotSaveId::ToDebugString() const
{
	const FString OwnerHash = OwnerKey.IsEmpty() ? TEXT("Invalid") : FMD5::HashAnsiString(*OwnerKey).Left(12);
	return FString::Printf(TEXT("Scope=%s OwnerHash=%s Slot=%s"), GetSaveScopeName(Scope), *OwnerHash, *SlotName);
}

void USaveGameSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bIsDeinitializing = false;
	RegisteredSaveSubsystems.Add(this);
}

void USaveGameSubsystem::Deinitialize()
{
	bIsDeinitializing = true;
	if (UWorld* World = GetWorld())
	{
		for (TPair<FString, FTimerHandle>& Pair : DeferredSaveTimers) World->GetTimerManager().ClearTimer(Pair.Value);
		for (TPair<FString, FTimerHandle>& Pair : OperationTimeoutTimers) World->GetTimerManager().ClearTimer(Pair.Value);
		for (TPair<FString, FTimerHandle>& Pair : RecoveryDecisionTimers) World->GetTimerManager().ClearTimer(Pair.Value);
	}
	DeferredSaveTimers.Empty();
	OperationTimeoutTimers.Empty();
	RecoveryDecisionTimers.Empty();
	DeferredSaveUsers.Empty();

	TArray<FRobotLoadSaveDetailedCallback> LoadCallbacks;
	TArray<FRobotWriteSaveCallback> WriteCallbacks;
	for (TPair<FString, FRobotSaveSlotState>& Pair : SlotStates)
	{
		for (FRobotLoadSaveDetailedCallback& Callback : Pair.Value.LoadCallbacks)
			if (Callback) LoadCallbacks.Add(MoveTemp(Callback));
		for (FRobotWriteSaveCallback& Callback : Pair.Value.ActiveSaveCallbacks)
			if (Callback) WriteCallbacks.Add(MoveTemp(Callback));
		for (FRobotWriteSaveCallback& Callback : Pair.Value.QueuedSaveCallbacks)
			if (Callback) WriteCallbacks.Add(MoveTemp(Callback));
	}
	SlotStates.Empty();
	DirtySaveKeys.Empty();
	AllSaveGames.Empty();
	ActiveSaveSnapshots.Empty();
	RegisteredSaveSubsystems.Remove(this);

	// 关闭阶段也必须结束回调，不能让业务永远等待；容器清空后再回调，避免重入。
	for (FRobotLoadSaveDetailedCallback& Callback : LoadCallbacks) Callback(false, false, nullptr);
	for (FRobotWriteSaveCallback& Callback : WriteCallbacks) Callback(false);
	Super::Deinitialize();
}

bool USaveGameSubsystem::ValidateAllLoadedPlayerIdentities(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId, const FString& ExpectedPlayerAccountId)
{
	if (!GameInstance || !UserId.IsValid() || !RobotPlayerIdentity::IsValidServerPlayerId(ExpectedPlayerAccountId)) return false;
	TArray<TWeakObjectPtr<USaveGameSubsystem>> Targets;
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem) { It.RemoveCurrent(); continue; }
		if (Subsystem->GetGameInstance() == GameInstance) Targets.Add(Subsystem);
	}
	bool bValid = true;
	for (const TWeakObjectPtr<USaveGameSubsystem>& WeakSubsystem : Targets)
		if (USaveGameSubsystem* Subsystem = WeakSubsystem.Get()) bValid &= Subsystem->ValidateLoadedPlayerIdentity(UserId, ExpectedPlayerAccountId);
	return bValid;
}

bool USaveGameSubsystem::ConfirmCreateNewSaveForPlayer(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId)
{
	if (!GameInstance || !UserId.IsValid()) return false;
	TArray<TWeakObjectPtr<USaveGameSubsystem>> Targets;
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem) { It.RemoveCurrent(); continue; }
		if (Subsystem->GetGameInstance() != GameInstance) continue;
		const FRobotSaveId SaveId = Subsystem->ResolveSaveId(UserId);
		const FRobotSaveSlotState* State = SaveId.IsValid()
			? Subsystem->SlotStates.Find(SaveId.ToCacheKey()) : nullptr;
		if (SaveId.Scope == ERobotSaveScope::Player && State && State->IsAwaitingRecoveryDecision())
		{
			Targets.Add(Subsystem);
		}
	}
	bool bStartedAny = false;
	for (const TWeakObjectPtr<USaveGameSubsystem>& WeakSubsystem : Targets)
	{
		if (USaveGameSubsystem* Subsystem = WeakSubsystem.Get())
		{
			bStartedAny |= Subsystem->ConfirmCreateNewSaveInternal(UserId);
		}
	}
	return bStartedAny;
}

bool USaveGameSubsystem::CancelSaveRecoveryForPlayer(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId)
{
	if (!GameInstance || !UserId.IsValid()) return false;
	TArray<TWeakObjectPtr<USaveGameSubsystem>> Targets;
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem) { It.RemoveCurrent(); continue; }
		if (Subsystem->GetGameInstance() != GameInstance) continue;
		const FRobotSaveId SaveId = Subsystem->ResolveSaveId(UserId);
		const FRobotSaveSlotState* State = SaveId.IsValid()
			? Subsystem->SlotStates.Find(SaveId.ToCacheKey()) : nullptr;
		if (SaveId.Scope == ERobotSaveScope::Player && State && State->IsAwaitingRecoveryDecision())
		{
			Targets.Add(Subsystem);
		}
	}
	bool bCancelledAny = false;
	for (const TWeakObjectPtr<USaveGameSubsystem>& WeakSubsystem : Targets)
	{
		if (USaveGameSubsystem* Subsystem = WeakSubsystem.Get())
		{
			bCancelledAny |= Subsystem->CancelSaveRecoveryInternal(UserId);
		}
	}
	return bCancelledAny;
}

ERobotSaveRuntimeState USaveGameSubsystem::GetPlayerSaveRuntimeState(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId)
{
	if (!GameInstance || !UserId.IsValid()) return ERobotSaveRuntimeState::Unloaded;
	ERobotSaveRuntimeState Result = ERobotSaveRuntimeState::Unloaded;
	int32 ResultPriority = GetSaveRuntimeStatePriority(Result);
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem)
		{
			It.RemoveCurrent();
			continue;
		}
		if (Subsystem->GetGameInstance() != GameInstance) continue;
		const ERobotSaveRuntimeState Candidate = Subsystem->GetSaveRuntimeState(UserId);
		const int32 CandidatePriority = GetSaveRuntimeStatePriority(Candidate);
		if (CandidatePriority > ResultPriority)
		{
			Result = Candidate;
			ResultPriority = CandidatePriority;
		}
	}
	return Result;
}

void USaveGameSubsystem::AutoSaveAllForUser(UGameInstance* GameInstance,
	const FUniqueNetIdRepl& UserId)
{
	// 自动保存只允许服务器调度；即使误从客户端调用，也不能把本地客户端状态写入服务器存档。
	if (!GameInstance || (GameInstance->GetWorld() && GameInstance->GetWorld()->GetNetMode() == NM_Client)) return;
	TArray<TWeakObjectPtr<USaveGameSubsystem>> Targets;
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem) { It.RemoveCurrent(); continue; }
		if (Subsystem->GetGameInstance() != GameInstance) continue;
		const FRobotSaveId SaveId = Subsystem->ResolveSaveId(UserId);
		if (!SaveId.IsValid()) continue;
		// 世界/本地存档只由无效 UserId 的统一事件保存一次，不能随每个玩家重复写。
		if (UserId.IsValid() && SaveId.Scope != ERobotSaveScope::Player) continue;
		if (!UserId.IsValid() && SaveId.Scope == ERobotSaveScope::Player) continue;
		if (!Subsystem->CanParticipateInUnifiedAutoSave(UserId)) continue;
		const FString Key = SaveId.ToCacheKey();
		const FRobotSaveSlotState* State = Subsystem->SlotStates.Find(Key);
		// 未加载或业务数据没有变化的模块不参与自动保存，避免每轮递增 Revision 并重复走
		// Main 的序列化和写入。事务和退出保存仍走 ServerSaveGame，
		// 不受此过滤影响。
		if (!State || !Subsystem->AllSaveGames.Contains(Key) || !State->NeedsNewSnapshot()) continue;
		Targets.Add(Subsystem);
	}
	// UE 的 AsyncSaveGameToSlot 会把 UObject 交给平台异步写入，但快照建立和部分
	// 序列化工作仍发生在游戏线程。因此把多个模块的快照建立错开到不同 Tick，
	// 避免登录/自动保存时同一帧集中序列化造成卡顿；磁盘 I/O 仍由 UE 异步完成。
	int32 DispatchIndex = 0;
	for (const TWeakObjectPtr<USaveGameSubsystem>& WeakSubsystem : Targets)
	{
		if (USaveGameSubsystem* Subsystem = WeakSubsystem.Get())
		{
			const TWeakObjectPtr<USaveGameSubsystem> WeakTarget(Subsystem);
			// FTimerManager 对 0 秒 Rate 会按清除计时器处理，首个任务也必须使用正延迟。
			const float DispatchDelay = static_cast<float>(++DispatchIndex) * 0.02f;
			if (UWorld* World = GameInstance->GetWorld())
			{
				FTimerHandle DispatchTimer;
				World->GetTimerManager().SetTimer(DispatchTimer, FTimerDelegate::CreateLambda(
					[WeakTarget, UserId]()
				{
					if (USaveGameSubsystem* Target = WeakTarget.Get())
					{
						// 真正开始建立快照前再次同步，避免分帧等待期间漏掉最新运行态变化。
						if (!Target->PrepareDataForUnifiedSave(UserId))
						{
							Target->ReportStorageIssue(UserId, Target->ResolveSaveId(UserId).ToCacheKey(),
								TEXT("Save.AutoSaveSnapshotDeferred"),
								NSLOCTEXT("RobotSaveGame", "AutoSaveSnapshotDeferred",
									"自动存档暂时无法形成一致快照，当前数据仍保留在内存中。"),
								ERobotPromptSeverity::Warning);
							Target->OnUnifiedAutoSaveCompleted(UserId, false);
							return;
						}
						Target->ServerSaveGame(UserId, [WeakTarget, UserId](const bool bSucceeded)
						{
							if (USaveGameSubsystem* CallbackTarget = WeakTarget.Get())
							{
								CallbackTarget->OnUnifiedAutoSaveCompleted(UserId, bSucceeded);
							}
						});
					}
				}), DispatchDelay, false);
				}
			else
			{
				Subsystem->ServerSaveGame(UserId);
			}
		}
	}
}

void USaveGameSubsystem::InvalidateCachedPlayerSaves(UGameInstance* GameInstance, const FUniqueNetIdRepl& UserId)
{
	if (!GameInstance || !UserId.IsValid()) return;
	TArray<TPair<TWeakObjectPtr<USaveGameSubsystem>, FString>> Targets;
	for (auto It = RegisteredSaveSubsystems.CreateIterator(); It; ++It)
	{
		USaveGameSubsystem* Subsystem = It->Get();
		if (!Subsystem) { It.RemoveCurrent(); continue; }
		if (Subsystem->GetGameInstance() != GameInstance) continue;
		const FRobotSaveId SaveId = Subsystem->ResolveSaveId(UserId);
		if (SaveId.IsValid() && SaveId.Scope == ERobotSaveScope::Player) Targets.Emplace(Subsystem, SaveId.ToCacheKey());
	}
	for (const TPair<TWeakObjectPtr<USaveGameSubsystem>, FString>& Target : Targets)
	{
		if (USaveGameSubsystem* Subsystem = Target.Key.Get())
		{
			Subsystem->AllSaveGames.Remove(Target.Value);
			Subsystem->InvalidateSaveGenerationAndPendingWrites(Target.Value);
		}
	}
}

void USaveGameSubsystem::Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveCallback Callback)
{
	if (!Callback) { Server_LoadSaveGame(UserId, FRobotLoadSaveDetailedCallback()); return; }
	Server_LoadSaveGame(UserId, [Callback = MoveTemp(Callback)](const bool bSucceeded, const bool, UBaseSaveGame* SaveGame) mutable
	{
		Callback(bSucceeded, SaveGame);
	});
}

void USaveGameSubsystem::Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveDetailedCallback Callback)
{
	Callback = GuardLoadCallback(UserId, MoveTemp(Callback));
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid())
	{
		ReportStorageIssue(UserId, FString(), TEXT("Save.InvalidIdentity"), NSLOCTEXT("RobotSaveGame", "InvalidIdentityLoad", "存档身份无效，无法读取玩家数据。"));
		if (Callback) Callback(false, false, nullptr);
		return;
	}
	const FString Key = SaveId.ToCacheKey();
	FRobotSaveSlotState& State = SlotStates.FindOrAdd(Key);
	State.UserId = UserId;
	State.SlotName = SaveId.SlotName;

	// 损坏存档进入恢复决定后，首次加载请求不能被后续请求清空。
	// 恢复决定、创建新档和新档写入验证共同构成一次加载屏障；所有期间到达的
	// Server_LoadSaveGame 请求都加入同一个回调队列，等 Confirm/Cancel 流程统一结束。
	// 特别注意：RecoveryPending 时 AllSaveGames 已经有新建内存对象，但新档尚未
	// 写入成功，不能因为缓存命中而提前通知业务进入世界。
	if (State.IsRecoveryLoadBlocked())
	{
		if (Callback) State.LoadCallbacks.Add(MoveTemp(Callback));
		return;
	}
	if (UBaseSaveGame* CachedSave = AllSaveGames.FindRef(Key))
	{
		if (Callback) Callback(true, false, CachedSave);
		return;
	}
	if (State.IsLoadActive())
	{
		if (Callback) State.LoadCallbacks.Add(MoveTemp(Callback));
		return;
	}
	// 登录加载完成后，逻辑存档只允许从内存读取。任何运行期再次请求平台加载
	// 都必须失败并通知，而不是悄悄启动第二条异步读盘链，避免覆盖运行中的内存状态。
	if (State.RuntimeState != ERobotSaveRuntimeState::Unloaded)
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.RuntimeLoadBlocked"),
			NSLOCTEXT("RobotSaveGame", "RuntimeLoadBlocked",
				"存档已经完成本次登录流程，运行期间不再动态读取磁盘；请重新进入游戏后重试。"),
			ERobotPromptSeverity::Warning);
		if (Callback) Callback(false, false, nullptr);
		return;
	}
	if (Callback) State.LoadCallbacks.Add(MoveTemp(Callback));
	State.RuntimeState = ERobotSaveRuntimeState::Loading;
	State.bSawExistingSlot = false;
	State.bSaveExistenceCheckFailed = false;
	State.ResetChangeTracking();
	if (ISaveGameSystem* SaveSystem = IPlatformFeaturesModule::Get().GetSaveGameSystem())
	{
		const ISaveGameSystem::ESaveExistsResult ExistsResult =
			SaveSystem->DoesSaveGameExistWithResult(*GetPhysicalSlotName(Key), RobotSaveUserIndex);
		if (ExistsResult == ISaveGameSystem::ESaveExistsResult::OK
			|| ExistsResult == ISaveGameSystem::ESaveExistsResult::Corrupt)
		{
			State.bSawExistingSlot = true;
		}
		else if (ExistsResult != ISaveGameSystem::ESaveExistsResult::DoesNotExist)
		{
			// UnspecifiedError 不能被误判为首次进入，否则可能用新档覆盖旧数据。
			State.bSaveExistenceCheckFailed = true;
			UE_LOG(LogRobotSaveGame, Error,
				TEXT("无法确认正式存档槽是否存在：Key=%s Result=%d"),
				*Key, static_cast<int32>(ExistsResult));
		}
	}
	else
	{
		State.bSaveExistenceCheckFailed = true;
		UE_LOG(LogRobotSaveGame, Error, TEXT("平台存档系统不可用，禁止把存档读取失败当成首次进入：Key=%s"), *Key);
	}
	State.Generation++;
	State.RequestId++;
	StartLoadMain(Key, State.Generation, State.RequestId);
}

bool USaveGameSubsystem::IsExpectedSaveClass(const UBaseSaveGame* SaveGame) const
{
	const TSubclassOf<UBaseSaveGame> ExpectedClass = const_cast<USaveGameSubsystem*>(this)->GetSaveGameClass();
	return IsValid(SaveGame) && ExpectedClass && SaveGame->IsA(ExpectedClass);
}

bool USaveGameSubsystem::FinalizeSaveSnapshot(UBaseSaveGame* SaveGame) const
{
	if (!IsExpectedSaveClass(SaveGame)) return false;
	SaveGame->SaveRevision = FMath::Max<int64>(0, SaveGame->SaveRevision) + 1;
	SaveGame->SchemaVersion = UBaseSaveGame::CurrentSchemaVersion;
	SaveGame->ContentVersion = UBaseSaveGame::CurrentContentVersion;
	SaveGame->SavedAtUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
	SaveGame->LastWriterDeviceId = FPlatformMisc::GetDeviceId();
	if (!SaveGame->ValidateSaveData() || !SaveGame->RefreshIntegrityHash()) return false;
	TArray<uint8> SerializedData;
	return UGameplayStatics::SaveGameToMemory(SaveGame, SerializedData)
		&& !SerializedData.IsEmpty() && SerializedData.Num() <= RobotMaximumSaveBytes;
}

bool USaveGameSubsystem::ApplyPersistedMetadata(UBaseSaveGame* Working,
	const UBaseSaveGame* PersistedSnapshot, const bool bBusinessChanged) const
{
	if (!Working || !PersistedSnapshot || !IsExpectedSaveClass(Working)
		|| !IsExpectedSaveClass(PersistedSnapshot))
	{
		return false;
	}

	// UE 已返回 Main 写入成功，工作对象必须从这个持久化基线继续递增 Revision。
	// 若异步保存期间业务对象发生过变化，只复制存档元数据，再为当前业务内容重算 Hash；
	// 不能把快照的业务字段复制回去，也不能让下一次保存再次从旧 Revision 开始。
	Working->SchemaVersion = PersistedSnapshot->SchemaVersion;
	Working->ContentVersion = PersistedSnapshot->ContentVersion;
	Working->SaveRevision = PersistedSnapshot->SaveRevision;
	Working->SavedAtUnixSeconds = PersistedSnapshot->SavedAtUnixSeconds;
	Working->LastWriterDeviceId = PersistedSnapshot->LastWriterDeviceId;
	if (bBusinessChanged)
	{
		Working->IntegrityHash.Reset();
		return Working->RefreshIntegrityHash() && Working->ValidateSaveData();
	}

	Working->IntegrityHash = PersistedSnapshot->IntegrityHash;
	// 变更序号未变化，业务字段与快照保持同一基线；不再为提交元数据重复
	// 序列化整个工作对象。加载阶段仍会执行完整 IntegrityHash 校验。
	return Working->ValidateSaveData();
}

bool USaveGameSubsystem::MigrateAndValidateSave(UBaseSaveGame* SaveGame) const
{
	if (!IsValid(SaveGame) || SaveGame->SchemaVersion > UBaseSaveGame::CurrentSchemaVersion
		|| SaveGame->ContentVersion > UBaseSaveGame::CurrentContentVersion) return false;
	if (SaveGame->SchemaVersion < UBaseSaveGame::CurrentSchemaVersion)
	{
		const int32 OldVersion = SaveGame->SchemaVersion;
		if (!SaveGame->MigrateFromVersion(OldVersion)) return false;
		SaveGame->SchemaVersion = UBaseSaveGame::CurrentSchemaVersion;
	}
	if (SaveGame->ContentVersion < UBaseSaveGame::CurrentContentVersion) return false;
	return SaveGame->ValidateSaveData();
}

bool USaveGameSubsystem::ValidateLoadedObject(UBaseSaveGame* SaveGame, bool& bOutMigrated, bool& bOutFutureVersion)
{
	bOutMigrated = false;
	bOutFutureVersion = false;
	if (!IsExpectedSaveClass(SaveGame)) return false;
	bOutFutureVersion = SaveGame->SchemaVersion > UBaseSaveGame::CurrentSchemaVersion
		|| SaveGame->ContentVersion > UBaseSaveGame::CurrentContentVersion;
	if (bOutFutureVersion) return false;
	const bool bWasOld = SaveGame->SchemaVersion < UBaseSaveGame::CurrentSchemaVersion
		|| SaveGame->ContentVersion < UBaseSaveGame::CurrentContentVersion;
	if (!MigrateAndValidateSave(SaveGame)) return false;
	if (bWasOld)
	{
		bOutMigrated = true;
		if (!SaveGame->RefreshIntegrityHash()) return false;
	}
	return SaveGame->HasValidIntegrityHash();
}

bool USaveGameSubsystem::IsCurrentOperation(const FString& Key, const uint64 Generation, const uint64 RequestId) const
{
	const FRobotSaveSlotState* State = SlotStates.Find(Key);
	return State && !bIsDeinitializing && State->Generation == Generation && State->RequestId == RequestId
		&& State->IsOperationActive();
}

UBaseSaveGame* USaveGameSubsystem::PrepareSaveSnapshot(UBaseSaveGame* Source)
{
	if (!Source || !IsExpectedSaveClass(Source)) return nullptr;
	UBaseSaveGame* Snapshot = DuplicateObject<UBaseSaveGame>(Source, this);
	if (!Snapshot) return nullptr;
	if (!FinalizeSaveSnapshot(Snapshot)) return nullptr;
	// FinalizeSaveSnapshot 已完成业务校验、完整序列化和 IntegrityHash 构建；
	// 不再对同一个快照调用 ValidateLoadedObject，避免重复完整序列化。
	return Snapshot;
}

UBaseSaveGame* USaveGameSubsystem::CreateFreshSave(const FUniqueNetIdRepl& UserId, const FString& SlotName,
	const FString& Key, const bool bPreserveExisting, const bool bNotifyPlayer, const TCHAR* Reason,
	const bool bScheduleInitialSave)
{
	if (bPreserveExisting) PreserveCorruptSaveForRecovery(UserId, SlotName);
	UBaseSaveGame* FreshSave = NewObject<UBaseSaveGame>(this, GetSaveGameClass());
	if (!IsValid(FreshSave))
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.CreateFreshFailed"), NSLOCTEXT("RobotSaveGame", "CreateFreshFailed", "存档异常且无法创建新存档，请检查磁盘空间后重试。"));
		return nullptr;
	}
	if (UserId.IsValid())
	{
		if (const UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
			FreshSave->PlayerAccountId = Server->GetPlayerAccountId(UserId);
	}
	AllSaveGames.Add(Key, FreshSave);
	DirtySaveKeys.Add(Key);
	FRobotSaveSlotState& State = SlotStates.FindOrAdd(Key);
	State.UserId = UserId;
	State.SlotName = SlotName;
	State.RecordBusinessChange();
	UE_LOG(LogRobotSaveGame, Warning, TEXT("创建默认内存存档：Key=%s ExistingArchived=%d Reason=%s"),
		*Key, bPreserveExisting ? 1 : 0, Reason ? Reason : TEXT("Unknown"));
	if (bNotifyPlayer)
	{
		if (bPreserveExisting)
		{
			NotifySaveRecovery(UserId, TEXT("Save.Recreated"),
				NSLOCTEXT("RobotSaveGame", "SaveRecreated", "已按恢复流程创建新的默认存档，原存档未被删除。"),
				ERobotPromptSeverity::Warning);
		}
		else
		{
			NotifySaveRecovery(UserId, TEXT("Save.Created"),
				NSLOCTEXT("RobotSaveGame", "SaveCreated", "未找到已有存档，已创建新的存档。"),
				ERobotPromptSeverity::Info);
		}
	}
	if (bScheduleInitialSave)
	{
		ScheduleDeferredSave(UserId, Key, 0.5f);
	}
	return FreshSave;
}

void USaveGameSubsystem::FinishLoad(const FUniqueNetIdRepl& UserId, const FString& Key, bool bWasSuccessful,
	const bool bSaveNotFound, UBaseSaveGame* SaveGame)
{
	FRobotSaveSlotState* StatePtr = SlotStates.Find(Key);
	if (!StatePtr)
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.LoadStateMissing"),
			NSLOCTEXT("RobotSaveGame", "LoadStateMissing",
				"存档加载状态异常，当前加载已结束，请重新进入或重试。"));
		return;
	}
	FRobotSaveSlotState& State = *StatePtr;
	CancelOperationTimer(Key);
	TArray<FRobotLoadSaveDetailedCallback> Callbacks = MoveTemp(State.LoadCallbacks);
	State.LoadCallbacks.Empty();
	if (!bWasSuccessful || !IsValid(SaveGame) || !IsExpectedSaveClass(SaveGame))
	{
		bWasSuccessful = false;
		SaveGame = nullptr;
	}
	if (bWasSuccessful && SaveGame)
	{
		// 新加载的对象建立新的内存基线；后续任何业务变化都从此序号继续递增。
		State.ResetChangeTracking();
		if (UserId.IsValid())
		{
			if (const UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
			{
				const FString BoundAccount = Server->GetPlayerAccountId(UserId);
				if (!BoundAccount.IsEmpty() && !SaveGame->PlayerAccountId.IsEmpty() && SaveGame->PlayerAccountId != BoundAccount)
				{
					ReportStorageIssue(UserId, Key, TEXT("Save.IdentityMismatch"),
						NSLOCTEXT("RobotSaveGame", "IdentityMismatch", "检测到存档身份不匹配，原存档未被覆盖；为保护数据，本次进入已取消。"),
						ERobotPromptSeverity::Error);
					// 身份不匹配不是“首次进入”，禁止创建空档替换原数据。
					State.RuntimeState = ERobotSaveRuntimeState::ReadOnly;
					bWasSuccessful = false;
					SaveGame = nullptr;
				}
				else if (SaveGame->PlayerAccountId.IsEmpty() && !BoundAccount.IsEmpty())
				{
					SaveGame->PlayerAccountId = BoundAccount;
					SaveGame->RefreshIntegrityHash();
					State.RecordBusinessChange();
					DirtySaveKeys.Add(Key);
				}
			}
		}
		if (SaveGame)
		{
			AllSaveGames.Add(Key, SaveGame);
			if (!State.HasUncommittedData())
			{
				State.RuntimeState = ERobotSaveRuntimeState::Loaded;
				DirtySaveKeys.Remove(Key);
			}
		}
	}
	if (!bWasSuccessful)
	{
		// 加载异常后禁止任何“加载期间排队”的写入继续执行，否则仍可能覆盖待恢复槽。
		if (!State.IsAwaitingRecoveryDecision() && State.RuntimeState != ERobotSaveRuntimeState::ReadOnly)
		{
			State.RuntimeState = ERobotSaveRuntimeState::LoadFailed;
		}
		State.ResetChangeTracking();
		DirtySaveKeys.Remove(Key);
		TArray<FRobotWriteSaveCallback> RejectedWriteCallbacks = MoveTemp(State.QueuedSaveCallbacks);
		State.QueuedSaveCallbacks.Empty();
		for (FRobotWriteSaveCallback& Callback : RejectedWriteCallbacks) if (Callback) Callback(false);
	}
	for (FRobotLoadSaveDetailedCallback& Callback : Callbacks) if (Callback) Callback(bWasSuccessful, bSaveNotFound, SaveGame);
}

void USaveGameSubsystem::StartLoadMain(const FString& Key, const uint64 Generation, const uint64 RequestId)
{
	if (!IsCurrentOperation(Key, Generation, RequestId)) return;
	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	UGameplayStatics::AsyncLoadGameFromSlot(GetPhysicalSlotName(Key), RobotSaveUserIndex,
		FAsyncLoadGameFromSlotDelegate::CreateLambda([WeakThis, Key, Generation, RequestId](const FString&, const int32, USaveGame* LoadedSave)
		{
			if (USaveGameSubsystem* Subsystem = WeakThis.Get()) Subsystem->HandleLoadMain(Key, Generation, RequestId, LoadedSave);
		}));
	ArmOperationTimeout(Key, Generation, RequestId);
}

void USaveGameSubsystem::HandleLoadMain(const FString& Key, const uint64 Generation, const uint64 RequestId, USaveGame* LoadedSave)
{
	if (!IsCurrentOperation(Key, Generation, RequestId)) return;
	CancelOperationTimer(Key);
	FRobotSaveSlotState& State = SlotStates.FindChecked(Key);
	UBaseSaveGame* SaveGame = Cast<UBaseSaveGame>(LoadedSave);
	bool bMigrated = false;
	bool bFuture = false;
	if (ValidateLoadedObject(SaveGame, bMigrated, bFuture))
	{
		if (State.RuntimeState == ERobotSaveRuntimeState::ReadOnly)
		{
			ReportStorageIssue(State.UserId, Key, TEXT("Save.FutureVersionBlocked"),
				NSLOCTEXT("RobotSaveGame", "FutureVersionBlockedMain", "检测到更高版本存档，本次进入已取消；不会使用旧备份覆盖或继续游戏。"),
				ERobotPromptSeverity::Error);
			FinishLoad(State.UserId, Key, false, false, nullptr);
			return;
		}
		FinishLoad(State.UserId, Key, true, false, SaveGame);
		if (bMigrated) ScheduleDeferredSave(State.UserId, Key, 0.1f);
		return;
	}
	const bool bMainExists = UGameplayStatics::DoesSaveGameExist(GetPhysicalSlotName(Key), RobotSaveUserIndex);
	if (bMainExists)
	{
		UE_LOG(LogRobotSaveGame, Warning, TEXT("Main 存档存在但未通过完整加载校验：Key=%s FutureVersion=%d"),
			*Key, bFuture ? 1 : 0);
	}
	if (bFuture)
	{
		State.RuntimeState = ERobotSaveRuntimeState::ReadOnly;
		ReportStorageIssue(State.UserId, Key, TEXT("Save.FutureVersionBlocked"),
			NSLOCTEXT("RobotSaveGame", "FutureVersionBlockedMainOnly",
				"存档版本高于当前程序，不能覆盖原文件；本次进入已取消，请更新游戏后重试。"),
			ERobotPromptSeverity::Error);
		FinishLoad(State.UserId, Key, false, false, nullptr);
		return;
	}

	// 单槽模式读取失败只能进入明确的恢复决定，不能把未知状态当成首次进入。
	if (State.bSaveExistenceCheckFailed)
	{
		ReportStorageIssue(State.UserId, Key, TEXT("Save.StorageCheckFailed"),
			NSLOCTEXT("RobotSaveGame", "StorageCheckFailedMainOnly",
				"平台存储检查失败，无法确认存档是否存在；原文件未被修改，本次进入已取消，请稍后重试。"),
			ERobotPromptSeverity::Error);
		FinishLoad(State.UserId, Key, false, false, nullptr);
		return;
	}
	if (bMainExists || State.bSawExistingSlot)
	{
		BeginRecoveryDecision(Key, TEXT("Save.RecoveryDecisionRequired"),
			NSLOCTEXT("RobotSaveGame", "RecoveryDecisionRequiredMainOnly",
				"存档损坏或读取失败，原存档已保留。请选择“创建新村”或“返回”；确认前不会覆盖原存档。"));
		return;
	}

	// 只有平台明确返回 Main 不存在时才创建首次默认档。
	UBaseSaveGame* FreshSave = CreateFreshSave(State.UserId, State.SlotName, Key, false, true, TEXT("NotFound"));
	FinishLoad(State.UserId, Key, FreshSave != nullptr, true, FreshSave);
}

void USaveGameSubsystem::BeginRecoveryDecision(const FString& Key, const FName Code, const FText& Message)
{
	FRobotSaveSlotState* StatePtr = SlotStates.Find(Key);
	if (!StatePtr || bIsDeinitializing) return;
	FRobotSaveSlotState& State = *StatePtr;
	const FRobotSaveId SaveId = ResolveSaveId(State.UserId, State.SlotName);
	if (!SaveId.IsValid() || SaveId.Scope != ERobotSaveScope::Player || !State.UserId.IsValid())
	{
		// 无效 UserId 会让 NotifySaveRecovery 广播到当前世界所有玩家。世界存档属于共享数据，
		// 不能只通知触发加载的第一个玩家，也不能静默失败后继续使用不完整世界。
		ReportStorageIssue(State.UserId, Key, TEXT("Save.WorldCorrupt"),
			FText::Format(NSLOCTEXT("RobotSaveGame", "WorldSaveCorrupt",
				"世界存档模块 {0} 已损坏且没有可用备份。本次进入已取消；请返回，或由服务器管理员确认创建新村。"),
				FText::FromString(State.SlotName)),
			ERobotPromptSeverity::Error);
		FinishLoad(State.UserId, Key, false, false, nullptr);
		return;
	}

	CancelOperationTimer(Key);
	CancelSaveTimer(Key);
	State.RuntimeState = ERobotSaveRuntimeState::AwaitingRecoveryDecision;
	State.Generation++;
	State.RequestId++;
	ReportStorageIssue(State.UserId, Key, Code, Message, ERobotPromptSeverity::Error);

	if (UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->ExtendPlayerLoadTimeout(State.UserId, RobotRecoveryLifecycleTimeoutSeconds);
	}
	if (UWorld* World = GetWorld())
	{
		FTimerHandle& Timer = RecoveryDecisionTimers.FindOrAdd(Key);
		World->GetTimerManager().ClearTimer(Timer);
		const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
		World->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateLambda([WeakThis, Key]()
		{
			if (USaveGameSubsystem* Subsystem = WeakThis.Get()) Subsystem->HandleRecoveryDecisionTimeout(Key);
		}), RobotRecoveryDecisionTimeoutSeconds, false);
		return;
	}
	HandleRecoveryDecisionTimeout(Key);
}

void USaveGameSubsystem::HandleRecoveryDecisionTimeout(const FString& Key)
{
	RecoveryDecisionTimers.Remove(Key);
	FRobotSaveSlotState* State = SlotStates.Find(Key);
	if (!State || !State->IsAwaitingRecoveryDecision()) return;
	ReportStorageIssue(State->UserId, Key, TEXT("Save.RecoveryDecisionTimeout"),
		NSLOCTEXT("RobotSaveGame", "RecoveryDecisionTimeout", "未在规定时间内选择存档恢复方式，本次进入已取消，原存档未被修改。"),
		ERobotPromptSeverity::Error);
	CancelSaveRecoveryForPlayer(GetGameInstance(), State->UserId);
}

bool USaveGameSubsystem::ConfirmCreateNewSaveInternal(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid() || SaveId.Scope != ERobotSaveScope::Player) return false;
	const FString Key = SaveId.ToCacheKey();
	FRobotSaveSlotState* State = SlotStates.Find(Key);
	if (!State || !State->IsAwaitingRecoveryDecision()) return false;
	if (FTimerHandle* Timer = RecoveryDecisionTimers.Find(Key))
	{
		if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(*Timer);
	}
	RecoveryDecisionTimers.Remove(Key);
	UBaseSaveGame* FreshSave = CreateFreshSave(UserId, SaveId.SlotName, Key, true, false,
		TEXT("PlayerConfirmedRecovery"), false);
	if (!FreshSave)
	{
		BeginRecoveryDecision(Key, TEXT("Save.RecoveryCreateFailed"),
			NSLOCTEXT("RobotSaveGame", "RecoveryCreateFailed", "无法创建新的存档，请检查服务器内存和存储状态后重试或取消进入。"));
		return false;
	}
	State->RuntimeState = ERobotSaveRuntimeState::RecoveryPending;

	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, FreshSave, [WeakThis, Key, UserId](const bool bSucceeded)
	{
		USaveGameSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		FRobotSaveSlotState* CurrentState = Subsystem->SlotStates.Find(Key);
		if (!CurrentState) return;
		if (!bSucceeded)
		{
			// 异步写入失败时 FinishSave 已经恢复到 AwaitingRecoveryDecision；
			// 但快照在派发前失败会同步回调 false，此时没有 FinishSave 可以负责恢复，
			// 必须显式重新打开恢复决定，否则首次加载回调会永久等待。
			if (!CurrentState->IsAwaitingRecoveryDecision())
			{
				Subsystem->BeginRecoveryDecision(Key, TEXT("Save.RecoverySaveFailed"),
					NSLOCTEXT("RobotSaveGame", "RecoverySaveFailedImmediate",
						"新存档快照创建失败，尚未允许进入；可以重试创建或取消进入。"));
			}
			return;
		}
		UBaseSaveGame* PersistedFreshSave = Subsystem->AllSaveGames.FindRef(Key);
		Subsystem->NotifySaveRecovery(UserId, TEXT("Save.RecoveryCreated"),
			NSLOCTEXT("RobotSaveGame", "RecoveryCreated", "新存档已写入并校验成功，正在继续进入世界。"),
			ERobotPromptSeverity::Success);
		Subsystem->FinishLoad(UserId, Key, PersistedFreshSave != nullptr, false, PersistedFreshSave);
	});
	return true;
}

bool USaveGameSubsystem::CancelSaveRecoveryInternal(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid() || SaveId.Scope != ERobotSaveScope::Player) return false;
	const FString Key = SaveId.ToCacheKey();
	FRobotSaveSlotState* State = SlotStates.Find(Key);
	if (!State || !State->IsAwaitingRecoveryDecision()) return false;
	if (FTimerHandle* Timer = RecoveryDecisionTimers.Find(Key))
	{
		if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(*Timer);
	}
	RecoveryDecisionTimers.Remove(Key);
	State->RuntimeState = ERobotSaveRuntimeState::LoadFailed;
	NotifySaveRecovery(UserId, TEXT("Save.RecoveryCancelled"),
		NSLOCTEXT("RobotSaveGame", "RecoveryCancelled", "已取消创建新存档，原存档未被修改，本次进入已结束。"),
		ERobotPromptSeverity::Warning);
	FinishLoad(UserId, Key, false, false, nullptr);
	return true;
}

void USaveGameSubsystem::HandleOperationTimeout(const FString& Key, const uint64 Generation, const uint64 RequestId)
{
	if (!IsCurrentOperation(Key, Generation, RequestId)) return;
	CancelOperationTimer(Key);
	FRobotSaveSlotState& State = SlotStates.FindChecked(Key);
	if (State.IsLoadActive())
	{
		// 超时只代表本次读取没有在期限内完成，不能推断为“没有存档”或“存档损坏”。
		// 原槽不动，返回失败并阻止进入，避免用默认档覆盖仍可能有效的数据。
		ReportStorageIssue(State.UserId, Key, TEXT("Save.LoadBlockedByTimeout"),
			NSLOCTEXT("RobotSaveGame", "LoadBlockedByTimeout", "存档读取超时，原存档未被修改；本次进入已取消，请稍后重试。"),
			ERobotPromptSeverity::Error);
		FinishLoad(State.UserId, Key, false, false, nullptr);
	}
	else if (State.IsSaveActive())
	{
		ReportStorageIssue(State.UserId, Key, TEXT("Save.OperationTimeout"),
			NSLOCTEXT("RobotSaveGame", "OperationTimeout", "存档保存超时，当前内存数据仍然保留，系统将在后续保存时再次尝试。"),
			ERobotPromptSeverity::Warning);
		FinishSave(Key, Generation, RequestId, false);
	}
}

void USaveGameSubsystem::ArmOperationTimeout(const FString& Key, const uint64 Generation,
	const uint64 RequestId)
{
	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	if (UWorld* World = GetWorld())
	{
		FTimerHandle& Timer = OperationTimeoutTimers.FindOrAdd(Key);
		World->GetTimerManager().ClearTimer(Timer);
		World->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateLambda(
			[WeakThis, Key, Generation, RequestId]()
			{
				if (USaveGameSubsystem* Subsystem = WeakThis.Get())
				{
					Subsystem->HandleOperationTimeout(Key, Generation, RequestId);
				}
			}), RobotOperationTimeoutSeconds, false);
		return;
	}

	// 没有 World 就无法建立超时保护；立即进入失败兜底，不能让回调永久挂起。
	HandleOperationTimeout(Key, Generation, RequestId);
}

void USaveGameSubsystem::Server_SaveSaveGame(const FUniqueNetIdRepl& UserId, UBaseSaveGame* InSaveGame, const FRobotWriteSaveCallback& OnSaveComplete)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	const FString Key = SaveId.ToCacheKey();
	FRobotWriteSaveCallback Callback = GuardWriteCallback(UserId, OnSaveComplete);
	if (!SaveId.IsValid() || !InSaveGame || !IsExpectedSaveClass(InSaveGame) || !InSaveGame->ValidateSaveData())
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.InvalidObject"), NSLOCTEXT("RobotSaveGame", "InvalidObject", "存档对象校验失败，本次保存已取消。"));
		if (Callback) Callback(false);
		return;
	}
	FRobotSaveSlotState& State = SlotStates.FindOrAdd(Key);
	State.UserId = UserId;
	State.SlotName = SaveId.SlotName;
	// 写入只能使用本次登录已经加载到内存的工作对象；不接受业务层临时构造的
	// 对象绕过登录加载流程直接覆盖正式槽。恢复流程创建的新对象已先登记到缓存，
	// 因此仍可在玩家确认“创建新村”后写入。
	if (AllSaveGames.FindRef(Key) != InSaveGame
		&& State.RuntimeState != ERobotSaveRuntimeState::RecoveryPending)
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.MemoryObjectRequired"),
			NSLOCTEXT("RobotSaveGame", "MemoryObjectRequired",
				"存档尚未完成登录加载，不能直接覆盖正式存档；请重新进入游戏。"),
			ERobotPromptSeverity::Warning);
		if (Callback) Callback(false);
		return;
	}
	if (State.IsAwaitingRecoveryDecision())
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.RecoveryDecisionPending"),
			NSLOCTEXT("RobotSaveGame", "RecoveryDecisionPending", "存档异常正在等待玩家选择，当前保存请求已取消。"),
			ERobotPromptSeverity::Warning);
		if (Callback) Callback(false);
		return;
	}
	if (State.IsReadOnly())
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.ReadOnly"), NSLOCTEXT("RobotSaveGame", "ReadOnly", "当前存档来自更新版本，只读保护已阻止覆盖。"), ERobotPromptSeverity::Warning);
		if (Callback) Callback(false);
		return;
	}
	AllSaveGames.Add(Key, InSaveGame);
	const bool bRecoverySave = State.RuntimeState == ERobotSaveRuntimeState::RecoveryPending;
	// 必须在建立快照前判断在途状态。保存期间的 N 次请求只记录一次“需要再保存”状态，
	// 不复制、不序列化 N 份即将被覆盖的快照；当前保存结束后再从最新内存对象建立一份快照。
	const bool bOperationActive = State.IsOperationActive();
	if (!bRecoverySave)
	{
		State.RecordBusinessChange();
	}
	DirtySaveKeys.Add(Key);
	if (bOperationActive)
	{
		State.QueuedSnapshotChangeSerial = State.SaveDataChangeSerial;
		if (Callback) State.QueuedSaveCallbacks.Add(MoveTemp(Callback));
		return;
	}
	UBaseSaveGame* Snapshot = PrepareSaveSnapshot(InSaveGame);
	if (!Snapshot)
	{
		State.MarkSnapshotFailed();
		ReportStorageIssue(UserId, Key, TEXT("Save.SnapshotFailed"), NSLOCTEXT("RobotSaveGame", "SnapshotFailed", "存档快照创建失败，内存数据仍保留；等待下一次存档事件再次尝试。"));
		if (Callback) Callback(false);
		return;
	}
	ActiveSaveSnapshots.Add(Key, Snapshot);
	State.ActiveSnapshotChangeSerial = State.SaveDataChangeSerial;
	if (Callback) State.ActiveSaveCallbacks.Add(MoveTemp(Callback));
	StartSave(Key);
}

void USaveGameSubsystem::StartSave(const FString& Key)
{
	FRobotSaveSlotState* StatePtr = SlotStates.Find(Key);
	if (!StatePtr || bIsDeinitializing || StatePtr->IsReadOnly() || StatePtr->IsOperationActive()) return;
	FRobotSaveSlotState& State = *StatePtr;
	const bool bRecoverySave = State.RuntimeState == ERobotSaveRuntimeState::RecoveryPending;
	if (!ActiveSaveSnapshots.Contains(Key))
	{
		if (!PrepareDataForUnifiedSave(State.UserId))
		{
			// 运行态尚不能形成一致快照（通常处于业务事务中间），保留 Changed，
			// 等下一次统一事件；不能拿旧 SaveGame 对象重试并误清新变化。
			return;
		}
		UBaseSaveGame* Snapshot = PrepareSaveSnapshot(AllSaveGames.FindRef(Key));
		if (!Snapshot)
		{
			State.MarkSnapshotFailed();
			ReportStorageIssue(State.UserId, Key, TEXT("Save.SnapshotFailed"), NSLOCTEXT("RobotSaveGame", "DeferredSnapshotFailed", "无法创建存档快照，内存数据仍保留；等待下一次存档事件再次尝试。"));
			return;
		}
		ActiveSaveSnapshots.Add(Key, Snapshot);
		State.ActiveSnapshotChangeSerial = State.SaveDataChangeSerial;
	}
	State.BeginSavingSnapshot(bRecoverySave);
	DirtySaveKeys.Add(Key);
	State.Generation++;
	State.RequestId++;
	const uint64 Generation = State.Generation;
	const uint64 RequestId = State.RequestId;
	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	// 单正式槽写入：UE 负责把 UObject 序列化并异步提交到平台存储；
	// 不再串行写多个槽，也不在运行期回读 Main，减少序列化、I/O 和主线程反序列化。
	// 写入回调失败时只保留内存脏状态并告知玩家。
	UGameplayStatics::AsyncSaveGameToSlot(ActiveSaveSnapshots.FindRef(Key), GetPhysicalSlotName(Key), RobotSaveUserIndex,
		FAsyncSaveGameToSlotDelegate::CreateLambda([WeakThis, Key, Generation, RequestId](const FString&, const int32, const bool bSucceeded)
		{
			if (USaveGameSubsystem* Subsystem = WeakThis.Get()) Subsystem->HandleMainSaved(Key, Generation, RequestId, bSucceeded);
		}));
	ArmOperationTimeout(Key, Generation, RequestId);
}

void USaveGameSubsystem::HandleMainSaved(const FString& Key, const uint64 Generation, const uint64 RequestId, const bool bSucceeded)
{
	if (!IsCurrentOperation(Key, Generation, RequestId)) return;
	CancelOperationTimer(Key);
	FRobotSaveSlotState& State = SlotStates.FindChecked(Key);
	if (!bSucceeded)
	{
		ReportStorageIssue(State.UserId, Key, TEXT("Save.MainWriteFailed"),
			NSLOCTEXT("RobotSaveGame", "MainWriteFailed", "正式存档写入失败，当前内存数据仍保留；下次统一保存时将再次尝试。"));
		FinishSave(Key, Generation, RequestId, false);
		return;
	}
	// AsyncSaveGameToSlot 的成功回调代表平台接受了整次写入；快照在派发前已经完成
	// ValidateSaveData、Revision/IntegrityHash 构建和业务一致性检查，因此这里直接提交
	// 内存基线，不再触发运行期间的动态加载。
	FinishSave(Key, Generation, RequestId, true);
}

void USaveGameSubsystem::FinishSave(const FString& Key, const uint64 Generation, const uint64 RequestId, const bool bSucceeded)
{
	if (!IsCurrentOperation(Key, Generation, RequestId)) return;
	CancelOperationTimer(Key);
	FRobotSaveSlotState& State = SlotStates.FindChecked(Key);
	const bool bWasRecoverySave = State.RuntimeState == ERobotSaveRuntimeState::RecoverySaving;
	TArray<FRobotWriteSaveCallback> Callbacks = MoveTemp(State.ActiveSaveCallbacks);
	State.ActiveSaveCallbacks.Empty();
	bool bFinalSucceeded = bSucceeded;
	UBaseSaveGame* PersistedSnapshot = ActiveSaveSnapshots.FindRef(Key);
	if (bFinalSucceeded)
	{
		UBaseSaveGame* Current = AllSaveGames.FindRef(Key);
		if (!Current || !PersistedSnapshot)
		{
			ReportStorageIssue(State.UserId, Key, TEXT("Save.CommitBaselineMissing"),
				NSLOCTEXT("RobotSaveGame", "CommitBaselineMissing",
					"存档已经写入，但内存提交基线丢失，系统将保留数据并等待下一次存档事件。"));
			bFinalSucceeded = false;
		}
		else
		{
			// 变更序号是业务写入的统一并发基线。保存期间没有新变更时，工作对象
			// 与不可变快照业务等价；无需再复制并完整序列化两个 UObject 做比较。
			const bool bBusinessEquivalent = State.SaveDataChangeSerial == State.ActiveSnapshotChangeSerial;
			if (!ApplyPersistedMetadata(Current, PersistedSnapshot, !bBusinessEquivalent))
			{
				ReportStorageIssue(State.UserId, Key, TEXT("Save.CommitBaselineInvalid"),
					NSLOCTEXT("RobotSaveGame", "CommitBaselineInvalid",
						"存档写入后的内存基线校验失败，系统将保留数据并等待下一次存档事件。"));
				bFinalSucceeded = false;
			}
			else
			{
				const bool bHasUncommittedChanges = State.CompleteSuccessfulSnapshot(bBusinessEquivalent);
				if (bHasUncommittedChanges) DirtySaveKeys.Add(Key); else DirtySaveKeys.Remove(Key);
			}
		}
	}
	ActiveSaveSnapshots.Remove(Key);
	State.ActiveSnapshotChangeSerial = 0;
	if (!bFinalSucceeded)
	{
		if (bWasRecoverySave)
		{
			AllSaveGames.Remove(Key);
			CancelSaveTimer(Key);
			for (FRobotWriteSaveCallback& Callback : Callbacks) if (Callback) Callback(false);
			BeginRecoveryDecision(Key, TEXT("Save.RecoverySaveFailed"),
				NSLOCTEXT("RobotSaveGame", "RecoverySaveFailed", "新存档写入失败，尚未允许进入；可以重试创建或取消进入。"));
			return;
		}
		State.MarkSnapshotFailed();
		DirtySaveKeys.Add(Key);
		TArray<FRobotWriteSaveCallback> QueuedCallbacks = MoveTemp(State.QueuedSaveCallbacks);
		State.QueuedSaveCallbacks.Empty();
		State.QueuedSnapshotChangeSerial = 0;
		for (FRobotWriteSaveCallback& Callback : Callbacks) if (Callback) Callback(false);
		for (FRobotWriteSaveCallback& Callback : QueuedCallbacks) if (Callback) Callback(false);
		return;
	}

	// 在派发完成回调前先稳定内部状态，避免回调重入时启动第二条并行保存链。
	const bool bHasQueuedSaveRequest = State.QueuedSnapshotChangeSerial != 0;
	if (!State.IsReadOnly() && bHasQueuedSaveRequest && !State.IsLoadActive())
	{
		State.QueuedSnapshotChangeSerial = 0;
		if (!PrepareDataForUnifiedSave(State.UserId))
		{
			ReportStorageIssue(State.UserId, Key, TEXT("Save.QueuedSnapshotDeferred"),
				NSLOCTEXT("RobotSaveGame", "QueuedSnapshotDeferred",
					"排队存档暂时无法形成一致快照，当前数据仍保留；等待下一次统一存档事件。"),
				ERobotPromptSeverity::Warning);
			TArray<FRobotWriteSaveCallback> QueuedCallbacks = MoveTemp(State.QueuedSaveCallbacks);
			State.QueuedSaveCallbacks.Empty();
			State.MarkSnapshotFailed();
			DirtySaveKeys.Add(Key);
			for (FRobotWriteSaveCallback& Callback : QueuedCallbacks) if (Callback) Callback(false);
		}
		else
		{
			UBaseSaveGame* QueuedSnapshot = PrepareSaveSnapshot(AllSaveGames.FindRef(Key));
			if (!QueuedSnapshot)
			{
				ReportStorageIssue(State.UserId, Key, TEXT("Save.QueuedSnapshotFailed"),
					NSLOCTEXT("RobotSaveGame", "QueuedSnapshotFailed",
						"排队存档快照创建失败，当前数据仍保留；等待下一次统一存档事件。"));
				TArray<FRobotWriteSaveCallback> QueuedCallbacks = MoveTemp(State.QueuedSaveCallbacks);
				State.QueuedSaveCallbacks.Empty();
				State.MarkSnapshotFailed();
				DirtySaveKeys.Add(Key);
				for (FRobotWriteSaveCallback& Callback : QueuedCallbacks) if (Callback) Callback(false);
			}
			else
			{
				State.ActiveSnapshotChangeSerial = State.SaveDataChangeSerial;
				ActiveSaveSnapshots.Add(Key, QueuedSnapshot);
				State.ActiveSaveCallbacks = MoveTemp(State.QueuedSaveCallbacks);
				State.QueuedSaveCallbacks.Empty();
				StartSave(Key);
			}
		}
	}
	// 保存成功但期间又有业务变化时只保留 Changed 状态，等待下一次统一存档事件。
	// 保存失败同样只进入 SaveFailed，不建立定时重试；这样不会形成 I/O 重试风暴，
	// 也保证下一次事件先让各模块重新生成一致快照。

	for (FRobotWriteSaveCallback& Callback : Callbacks) if (Callback) Callback(true);
}

void USaveGameSubsystem::ScheduleDeferredSave(const FUniqueNetIdRepl& UserId, const FString& Key, const float DelaySeconds)
{
	if (bIsDeinitializing) return;
	UWorld* World = GetWorld();
	if (!World)
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.DeferredTimerUnavailable"),
			NSLOCTEXT("RobotSaveGame", "DeferredTimerUnavailable",
				"自动存档定时器不可用，当前数据仍保留在内存中。"));
		return;
	}
	DeferredSaveUsers.Add(Key, UserId);
	FTimerHandle& Timer = DeferredSaveTimers.FindOrAdd(Key);
	World->GetTimerManager().ClearTimer(Timer);
	const TWeakObjectPtr<USaveGameSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateLambda([WeakThis, Key]()
	{
		if (USaveGameSubsystem* Subsystem = WeakThis.Get())
		{
			const FUniqueNetIdRepl UserId = Subsystem->DeferredSaveUsers.FindRef(Key);
			Subsystem->DeferredSaveTimers.Remove(Key);
			Subsystem->DeferredSaveUsers.Remove(Key);
			Subsystem->ServerSaveGame(UserId);
		}
	}), FMath::Max(0.1f, DelaySeconds), false);
}

void USaveGameSubsystem::CancelOperationTimer(const FString& Key)
{
	if (FTimerHandle* Timer = OperationTimeoutTimers.Find(Key))
		if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(*Timer);
	OperationTimeoutTimers.Remove(Key);
}

void USaveGameSubsystem::CancelSaveTimer(const FString& Key)
{
	if (FTimerHandle* Timer = DeferredSaveTimers.Find(Key)) if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(*Timer);
	DeferredSaveTimers.Remove(Key);
	DeferredSaveUsers.Remove(Key);
	if (FTimerHandle* Timer = RecoveryDecisionTimers.Find(Key)) if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(*Timer);
	RecoveryDecisionTimers.Remove(Key);
}

void USaveGameSubsystem::InvalidateSaveGenerationAndPendingWrites(const FString& Key)
{
	CancelSaveTimer(Key);
	CancelOperationTimer(Key);
	FRobotSaveSlotState* State = SlotStates.Find(Key);
	if (!State) return;
	State->Generation++;
	State->RequestId++;
	State->RuntimeState = ERobotSaveRuntimeState::Unloaded;
	State->ResetChangeTracking();
	TArray<FRobotWriteSaveCallback> WriteCallbacks;
	for (FRobotWriteSaveCallback& Callback : State->ActiveSaveCallbacks) if (Callback) WriteCallbacks.Add(MoveTemp(Callback));
	for (FRobotWriteSaveCallback& Callback : State->QueuedSaveCallbacks) if (Callback) WriteCallbacks.Add(MoveTemp(Callback));
	State->ActiveSaveCallbacks.Empty();
	State->QueuedSaveCallbacks.Empty();
	for (FRobotLoadSaveDetailedCallback& Callback : State->LoadCallbacks) if (Callback) Callback(false, false, nullptr);
	State->LoadCallbacks.Empty();
	ActiveSaveSnapshots.Remove(Key);
	DirtySaveKeys.Remove(Key);
	for (FRobotWriteSaveCallback& Callback : WriteCallbacks) Callback(false);
}

void USaveGameSubsystem::NotifySaveRecovery(const FUniqueNetIdRepl& UserId, const FName Code, const FText& Message, const ERobotPromptSeverity Severity)
{
	UWorld* World = GetWorld();
	if (!World) return;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		ARobotPlayerController* Controller = Cast<ARobotPlayerController>(It->Get());
		if (!Controller || (UserId.IsValid() && (!Controller->PlayerState || !RobotPlayerIdentity::Matches(Controller->PlayerState->GetUniqueId(), UserId)))) continue;
		Controller->NotifyClientPrompt(Code, Message, Severity);
	}
}

void USaveGameSubsystem::ReportStorageIssue(const FUniqueNetIdRepl& UserId, const FString& Key, const FName Code, const FText& Message, const ERobotPromptSeverity Severity)
{
	// 最高优先级规则：任何问题必须同时有日志和游戏事件，禁止只 return false。
	if (Severity == ERobotPromptSeverity::Error)
	{
		UE_LOG(LogRobotSaveGame, Error, TEXT("Storage issue Severity=%d Code=%s Key=%s Message=%s"), static_cast<int32>(Severity), *Code.ToString(), Key.IsEmpty() ? TEXT("<invalid>") : *Key, *Message.ToString());
	}
	else
	{
		UE_LOG(LogRobotSaveGame, Warning, TEXT("Storage issue Severity=%d Code=%s Key=%s Message=%s"), static_cast<int32>(Severity), *Code.ToString(), Key.IsEmpty() ? TEXT("<invalid>") : *Key, *Message.ToString());
	}
	NotifySaveRecovery(UserId, Code, Message, Severity);
}

FRobotLoadSaveDetailedCallback USaveGameSubsystem::GuardLoadCallback(const FUniqueNetIdRepl& UserId, FRobotLoadSaveDetailedCallback Callback) const
{
	if (!Callback) return Callback;
	const UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!Server) return Callback;
	const FRobotPlayerLifecycleContext Context = Server->CaptureLifecycleContext(UserId);
	if (!Context.IsValid()) return Callback;
	const TWeakObjectPtr<UServerSubsystem> WeakServer(const_cast<UServerSubsystem*>(Server));
	return [WeakServer, Context, Callback = MoveTemp(Callback)](const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* SaveGame) mutable
	{
		if (UServerSubsystem* CurrentServer = WeakServer.Get())
		{
			CurrentServer->ExecuteInLifecycleContext(Context, [Callback = MoveTemp(Callback), bSucceeded, bSaveNotFound, SaveGame]() mutable
			{
				if (Callback) Callback(bSucceeded, bSaveNotFound, SaveGame);
			});
			return;
		}
		if (Callback) Callback(bSucceeded, bSaveNotFound, SaveGame);
	};
}

FRobotWriteSaveCallback USaveGameSubsystem::GuardWriteCallback(const FUniqueNetIdRepl& UserId, FRobotWriteSaveCallback Callback) const
{
	if (!Callback) return Callback;
	const UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!Server) return Callback;
	const FRobotPlayerLifecycleContext Context = Server->CaptureLifecycleContext(UserId);
	if (!Context.IsValid()) return Callback;
	const TWeakObjectPtr<UServerSubsystem> WeakServer(const_cast<UServerSubsystem*>(Server));
	return [WeakServer, Context, Callback = MoveTemp(Callback)](const bool bSucceeded) mutable
	{
		if (UServerSubsystem* CurrentServer = WeakServer.Get())
		{
			CurrentServer->ExecuteInLifecycleContext(Context, [Callback = MoveTemp(Callback), bSucceeded]() mutable
			{
				if (Callback) Callback(bSucceeded);
			});
			return;
		}
		if (Callback) Callback(bSucceeded);
	};
}

bool USaveGameSubsystem::ValidateLoadedPlayerIdentity(const FUniqueNetIdRepl& UserId, const FString& ExpectedPlayerAccountId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid() || SaveId.Scope != ERobotSaveScope::Player) return true;
	UBaseSaveGame* SaveGame = AllSaveGames.FindRef(SaveId.ToCacheKey());
	if (!SaveGame) return true;
	if (SaveGame->PlayerAccountId.IsEmpty())
	{
		SaveGame->PlayerAccountId = ExpectedPlayerAccountId;
		ScheduleDeferredSave(UserId, SaveId.ToCacheKey(), 0.1f);
		return true;
	}
	if (SaveGame->PlayerAccountId == ExpectedPlayerAccountId) return true;
	ReportStorageIssue(UserId, SaveId.ToCacheKey(), TEXT("Save.PlayerIdentityMismatch"),
		NSLOCTEXT("RobotSaveGame", "PlayerIdentityMismatch", "玩家身份与存档不匹配，原存档已保留；本次进入已取消。"),
		ERobotPromptSeverity::Error);
	if (FRobotSaveSlotState* State = SlotStates.Find(SaveId.ToCacheKey()))
	{
		State->RuntimeState = ERobotSaveRuntimeState::ReadOnly;
		State->ResetChangeTracking();
	}
	DirtySaveKeys.Remove(SaveId.ToCacheKey());
	CancelSaveTimer(SaveId.ToCacheKey());
	return false;
}

bool USaveGameSubsystem::EnsureSaveGameAfterLoad(const FUniqueNetIdRepl& UserId, const bool bSucceeded, const bool bSaveNotFound)
{
	static_cast<void>(UserId);
	static_cast<void>(bSaveNotFound);
	// 所有失败都已经由统一加载层记录日志并发送玩家事件。这里只把结果传给业务模块，
	// 禁止业务模块再次创建空档，也避免同一次故障向玩家重复推送相同提示。
	return bSucceeded;
}

bool USaveGameSubsystem::PreserveCorruptSaveForRecovery(const FUniqueNetIdRepl& UserId, const FString& SlotName)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId, SlotName);
	if (!SaveId.IsValid())
	{
		ReportStorageIssue(UserId, FString(), TEXT("Save.PreserveIdentityInvalid"),
			NSLOCTEXT("RobotSaveGame", "PreserveIdentityInvalid",
				"损坏存档的身份无效，无法保留恢复现场。"));
		return false;
	}
	// UE 原生 SaveGame 槽由平台管理，没有跨平台 rename API；这里绝不删除。
	// 在玩家确认创建新档之前不会写回 Main；确认后才允许按明确选择覆盖正式槽。
	UE_LOG(LogRobotSaveGame, Warning, TEXT("保留疑似损坏的原生存档现场，未执行删除：%s"), *SaveId.ToDebugString());
	return true;
}

void USaveGameSubsystem::MarkSaveDataChanged(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid()) return;
	const FString Key = SaveId.ToCacheKey();
	// 只有已经加载的工作对象才能被标脏；未加载对象绝不能因为自动保存而创建或覆盖槽位。
	if (!AllSaveGames.Contains(Key)) return;
	FRobotSaveSlotState& State = SlotStates.FindOrAdd(Key);
	if (State.IsReadOnly()) return;
	State.UserId = UserId;
	State.SlotName = SaveId.SlotName;
	State.RecordBusinessChange();
	DirtySaveKeys.Add(Key);
}

bool USaveGameSubsystem::HasUncommittedSaveData(const FUniqueNetIdRepl& UserId) const
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid()) return false;
	const FString Key = SaveId.ToCacheKey();
	const FRobotSaveSlotState* State = SlotStates.Find(Key);
	return State && AllSaveGames.Contains(Key) && State->HasUncommittedData() && !State->IsReadOnly();
}

void USaveGameSubsystem::ServerSaveGame(const FUniqueNetIdRepl& UserId)
{
	ServerSaveGame(UserId, FRobotWriteSaveCallback());
}

void USaveGameSubsystem::ServerSaveGame(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& OnSaveComplete)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	const FString Key = SaveId.ToCacheKey();
	if (UBaseSaveGame* SaveGame = SaveId.IsValid() ? AllSaveGames.FindRef(Key) : nullptr)
	{
		Server_SaveSaveGame(UserId, SaveGame, OnSaveComplete);
		return;
	}
	ReportStorageIssue(UserId, Key, TEXT("Save.NotLoaded"), NSLOCTEXT("RobotSaveGame", "NotLoaded", "存档尚未加载完成，本次保存已延后。"), ERobotPromptSeverity::Warning);
	if (OnSaveComplete) OnSaveComplete(false);
}

ERobotSaveRuntimeState USaveGameSubsystem::GetSaveRuntimeState(const FUniqueNetIdRepl& UserId) const
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid()) return ERobotSaveRuntimeState::Unloaded;
	const FRobotSaveSlotState* State = SlotStates.Find(SaveId.ToCacheKey());
	return State ? State->RuntimeState : ERobotSaveRuntimeState::Unloaded;
}

FString USaveGameSubsystem::GetPhysicalSlotName(const FString& Key) const
{
	return FString::Printf(TEXT("RobotSave_V4_%s_Main"), *FMD5::HashAnsiString(*Key));
}

FUniqueNetIdRepl USaveGameSubsystem::Client_GetPlatformUserId(const ULocalPlayer* LocalPlayer) const
{
	if (!LocalPlayer) LocalPlayer = GetGameInstance() ? GetGameInstance()->GetFirstGamePlayer() : nullptr;
	const int32 LocalUserNum = LocalPlayer ? FMath::Max(0, LocalPlayer->GetLocalPlayerIndex()) : 0;
	if (LocalPlayer && LocalPlayer->PlayerController && LocalPlayer->PlayerController->PlayerState)
	{
		const FUniqueNetIdRepl PlayerStateId = LocalPlayer->PlayerController->PlayerState->GetUniqueId();
		if (PlayerStateId.IsValid()) return PlayerStateId;
	}
	if (LocalPlayer)
	{
		const FUniqueNetIdRepl PreferredId = LocalPlayer->GetPreferredUniqueNetId();
		if (PreferredId.IsValid()) return PreferredId;
	}
	if (GetWorld() && GetWorld()->GetNetMode() == NM_Standalone)
	{
		const FUniqueNetIdRef LocalId = FUniqueNetIdString::Create(
			FString::Printf(TEXT("LocalPlayer_%d"), LocalUserNum), FName(TEXT("RobotLocal")));
		return FUniqueNetIdRepl(LocalId);
	}
	return FUniqueNetIdRepl();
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
	if (SaveId.OwnerKey.IsEmpty()) SaveId.OwnerKey = UserId.IsValid() ? RobotPlayerIdentity::MakeKey(UserId) : TEXT("LocalUser");
	if (SaveId.SlotName.IsEmpty()) SaveId.SlotName = TEXT("Default");
	return SaveId;
}

FString USaveGameSubsystem::GetSlotName() const { return TEXT("Default"); }

TSubclassOf<UBaseSaveGame> USaveGameSubsystem::GetSaveGameClass() { return UBaseSaveGame::StaticClass(); }

void USaveGameSubsystem::InitSaveGame(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	if (!SaveId.IsValid())
	{
		ReportStorageIssue(UserId, FString(), TEXT("Save.InvalidIdentity"), NSLOCTEXT("RobotSaveGame", "InvalidIdentityInit", "存档身份无效，无法初始化存档。"));
		return;
	}
	const FString Key = SaveId.ToCacheKey();
	if (const FRobotSaveSlotState* State = SlotStates.Find(Key); State && State->IsReadOnly())
	{
		ReportStorageIssue(UserId, Key, TEXT("Save.ExplicitInitializationBlocked"),
			NSLOCTEXT("RobotSaveGame", "ExplicitInitializationBlocked", "存档加载异常尚未处理，已阻止创建空存档，原数据未被覆盖。"),
			ERobotPromptSeverity::Error);
		return;
	}
	CreateFreshSave(UserId, SaveId.SlotName, Key, false, false, TEXT("ExplicitInitialization"));
}

void USaveGameSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
}
