#include "MonsterSubsystem.h"

#include "Engine/World.h"
#include "TimerManager.h"
#include "MonsterCharacter.h"
#include "MonsterCorpseActor.h"
#include "MonsterAttributeComponent.h"
#include "MonsterRuntimeComponent.h"
#include "MonsterSettings.h"
#include "Robot/Modules/Chest/TreasureChestSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"

namespace
{
	const FName MonsterWorldSaveParticipant(TEXT("MonsterWorld"));
	int64 NowUnixSeconds()
	{
		return FDateTime::UtcNow().ToUnixTimestamp();
	}

	bool IsServerWorld(const UWorld* World)
	{
		return World && World->GetNetMode() != NM_Client;
	}
}

void UMonsterSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(RespawnTickTimer, this,
			&UMonsterSubsystem::TickRespawns, 1.0f, true);
	}
}

void UMonsterSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerAutoSave.RemoveAll(this);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(RespawnTickTimer);
		World->GetTimerManager().ClearTimer(PeriodicSaveTimer);
	}
	ActiveMonsters.Empty();
	DeadMonsters.Empty();
	RestoredCorpses.Empty();
	PendingRespawnUnixSeconds.Empty();
	SuppressedRemovalRespawns.Empty();
	RuntimeSaveData.Empty();
	PendingLoadPlayers.Empty();
	bWorldSaveReady = false;
	bWorldLoadInProgress = false;
	bWorldDirty = false;
	Super::Deinitialize();
}

FString UMonsterSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid()) return Super::GetSaveOwnerKey(UserId);
	const UGameInstance* GameInstance = GetGameInstance();
	const UWorldContextSubsystem* Context = GameInstance
		? GameInstance->GetSubsystem<UWorldContextSubsystem>() : nullptr;
	const FString Namespace = Context ? Context->GetWorldSaveNamespace() : FString();
	return Namespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *Namespace);
}

ERobotSaveScope UMonsterSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString UMonsterSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_Monster);
}

TSubclassOf<UBaseSaveGame> UMonsterSubsystem::GetSaveGameClass()
{
	return UMonsterWorldSaveGame::StaticClass();
}

bool UMonsterSubsystem::PrepareDataForUnifiedSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldDirty) return true;
	if (!bWorldSaveReady || !IsServerWorld(GetWorld())) return false;
	if (!PrepareMonsterWorldState()) return false;
	AutoSavePreparedWorldRevision = WorldDataRevision;
	return true;
}

void UMonsterSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(MonsterWorldSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UMonsterSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UMonsterSubsystem::OnServerQuitGame);
	Server->OnServerAutoSave.AddDynamic(this, &UMonsterSubsystem::OnServerAutoSave);
}

void UMonsterSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(RespawnTickTimer, this,
			&UMonsterSubsystem::TickRespawns, 1.0f, true);
	}
	if (UserId.IsValid()) PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		if (UserId.IsValid()) CompletePendingLoads(true);
		return;
	}
	if (bWorldLoadInProgress) return;
	bWorldLoadInProgress = true;
	Server_LoadSaveGame(FUniqueNetIdRepl(), [this](const bool bSucceeded, UBaseSaveGame* SaveGame)
	{
		bWorldLoadInProgress = false;
		RuntimeSaveData.Reset();
		if (bSucceeded)
		{
			if (const UMonsterWorldSaveGame* Loaded = Cast<UMonsterWorldSaveGame>(SaveGame)) RuntimeSaveData = Loaded->Spawns;
		}
		bWorldSaveReady = bSucceeded && Cast<UMonsterWorldSaveGame>(SaveGame) != nullptr
			&& GetSaveGame<UMonsterWorldSaveGame>(FUniqueNetIdRepl()) != nullptr;
		if (bWorldSaveReady)
		{
			InitializeConfiguredSpawns();
			ConfigurePeriodicSave();
		}
		CompletePendingLoads(bWorldSaveReady);
	});
}

void UMonsterSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	const TMap<FString, FUniqueNetIdRepl> Pending = MoveTemp(PendingLoadPlayers);
	PendingLoadPlayers.Empty();
	if (!Server) return;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Pending)
		Server->CompletePlayerLoad(Pair.Value, MonsterWorldSaveParticipant, bSucceeded);
}

void UMonsterSubsystem::InitializeConfiguredSpawns()
{
	const UMonsterSettings* Settings = UMonsterSettings::Get();
	FString Error;
	if (!Settings || !Settings->Validate(Error))
	{
		UE_LOG(LogTemp, Error, TEXT("怪物配置校验失败：%s"), *Error);
		return;
	}
	for (const FMonsterSpawnDefinition& Spawn : Settings->SpawnDefinitions)
	{
		if (!Spawn.bEnabled) continue;
		if (const FMonsterWorldSaveData* Saved = FindSavedSpawn(Spawn.SpawnId))
		{
			if (!Saved->bAlive && Saved->NextRespawnUnixSeconds > NowUnixSeconds())
			{
				ScheduleRespawn(Spawn, Saved->NextRespawnUnixSeconds);
				SpawnConfiguredCorpse(Spawn, Saved);
				continue;
			}
			if (!Saved->bAlive && !CleanupMonsterCorpse(Spawn.SpawnId))
			{
				ScheduleRespawn(Spawn, NowUnixSeconds() + 1);
				continue;
			}
			if (Saved->bAlive && !CleanupMonsterCorpse(Spawn.SpawnId))
			{
				ScheduleRespawn(Spawn, NowUnixSeconds() + 1);
				continue;
			}
			SpawnConfiguredMonster(Spawn, Saved);
		}
		else if (Spawn.InitialSpawnDelay > UE_KINDA_SMALL_NUMBER)
		{
			ScheduleRespawn(Spawn, NowUnixSeconds() + FMath::CeilToInt64(Spawn.InitialSpawnDelay));
		}
		else
		{
			if (CleanupMonsterCorpse(Spawn.SpawnId))
			{
				SpawnConfiguredMonster(Spawn);
			}
			else
			{
				ScheduleRespawn(Spawn, NowUnixSeconds() + 1);
			}
		}
	}
	if (bWorldDirty) ServerSaveGame(FUniqueNetIdRepl());
}

void UMonsterSubsystem::ConfigurePeriodicSave()
{
	// 自动保存由 UServerSubsystem 统一调度，不再由怪物模块创建周期定时器。
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(PeriodicSaveTimer);
}

void UMonsterSubsystem::PeriodicSaveTick()
{
	// 兼容旧调用点，禁止怪物模块自行写盘；统一转发给服务器调度器。
	if (UServerSubsystem* ServerSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		ServerSubsystem->RequestAutoSaveAll();
	}
}

void UMonsterSubsystem::OnServerAutoSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldSaveReady || !IsServerWorld(GetWorld()) || !bWorldDirty) return;
	if (!HasUncommittedSaveData(UserId))
	{
		bWorldDirty = false;
		return;
	}
	// 真正的运行态复制由统一门面紧接着调用 PrepareDataForUnifiedSave 完成。
}

void UMonsterSubsystem::OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded)
{
	if (!UserId.IsValid() && bSucceeded && !HasUncommittedSaveData(UserId))
	{
		if (AutoSavePreparedWorldRevision == WorldDataRevision)
		{
			bWorldDirty = false;
		}
		else
		{
			MarkSaveDataChanged(UserId);
		}
	}
}

const FMonsterSpawnDefinition* UMonsterSubsystem::FindSpawn(const FName SpawnId) const
{
	const UMonsterSettings* Settings = UMonsterSettings::Get();
	if (!Settings) return nullptr;
	for (const FMonsterSpawnDefinition& Spawn : Settings->SpawnDefinitions)
		if (Spawn.SpawnId == SpawnId) return &Spawn;
	return nullptr;
}

const FMonsterDefinition* UMonsterSubsystem::FindDefinition(const FName MonsterId) const
{
	const UMonsterSettings* Settings = UMonsterSettings::Get();
	return Settings ? Settings->FindMonsterDefinition(MonsterId) : nullptr;
}

const FMonsterWorldSaveData* UMonsterSubsystem::FindSavedSpawn(const FName SpawnId) const
{
	return RuntimeSaveData.Find(SpawnId);
}

void UMonsterSubsystem::SpawnConfiguredMonster(const FMonsterSpawnDefinition& Spawn,
	const FMonsterWorldSaveData* SavedData)
{
	if (!GetWorld() || ActiveMonsters.Contains(Spawn.SpawnId) || PendingRespawnUnixSeconds.Contains(Spawn.SpawnId)) return;
	const FMonsterDefinition* Definition = FindDefinition(Spawn.MonsterId);
	if (!Definition || Definition->MonsterClass.IsNull()) return;
	UClass* MonsterClass = Definition->MonsterClass.LoadSynchronous();
	if (!MonsterClass || !MonsterClass->IsChildOf(AMonsterCharacter::StaticClass())) return;
	const FTransform Transform = SavedData && SavedData->bAlive && SavedData->Transform.IsValid()
		? SavedData->Transform : Spawn.SpawnTransform;
	AMonsterCharacter* Monster = GetWorld()->SpawnActorDeferred<AMonsterCharacter>(MonsterClass, Transform,
		nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
	if (!Monster) return;
	if (!Monster->Server_InitializeMonster(Spawn.SpawnId, *Definition, Spawn.PatrolPoints,
		Spawn.SpawnTransform.GetLocation(), Definition->bPersistCurrentAttributes && SavedData && SavedData->bAlive
			? SavedData->CurrentAttributes : TMap<FGameplayTag, float>()))
	{
		Monster->Destroy();
		return;
	}
	Monster->FinishSpawning(Transform);
	ActiveMonsters.Add(Spawn.SpawnId, Monster);
	FMonsterWorldSaveData& RuntimeData = RuntimeSaveData.FindOrAdd(Spawn.SpawnId);
	RuntimeData.SpawnId = Spawn.SpawnId;
	RuntimeData.MonsterId = Spawn.MonsterId;
	RuntimeData.Transform = Monster->GetActorTransform();
	RuntimeData.bAlive = true;
	RuntimeData.NextRespawnUnixSeconds = 0;
	RuntimeData.CurrentAttributes.Reset();
	RuntimeData.bCorpseActive = false;
	RuntimeData.CorpseTransform = FTransform::Identity;
	if (Definition->bPersistCurrentAttributes)
	{
		Monster->GetMonsterAttributes()->GetCurrentAttributeSnapshot(RuntimeData.CurrentAttributes);
	}
	MarkWorldDirty();
	OnMonsterSpawnStateChanged.Broadcast(Spawn.SpawnId);
}

FString UMonsterSubsystem::MakeRewardChestId(const FName SpawnId) const
{
	return SpawnId.IsNone() ? FString() : FString::Printf(TEXT("MonsterReward_%s"), *SpawnId.ToString());
}

void UMonsterSubsystem::SpawnConfiguredCorpse(const FMonsterSpawnDefinition& Spawn,
	const FMonsterWorldSaveData* SavedData)
{
	if (!GetWorld() || RestoredCorpses.Contains(Spawn.SpawnId)) return;
	const FMonsterDefinition* Definition = FindDefinition(Spawn.MonsterId);
	if (!Definition) return;
	const bool bHasItemReward = !Definition->Reward.ItemId.IsEmpty() && Definition->Reward.ItemCount > 0;
	const FString ChestId = bHasItemReward ? MakeRewardChestId(Spawn.SpawnId) : FString();
	const FTransform Transform = SavedData && SavedData->bCorpseActive && SavedData->CorpseTransform.IsValid()
		? SavedData->CorpseTransform : (SavedData && SavedData->Transform.IsValid() ? SavedData->Transform : Spawn.SpawnTransform);
	AMonsterCorpseActor* Corpse = GetWorld()->SpawnActorDeferred<AMonsterCorpseActor>(
		AMonsterCorpseActor::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
	if (!Corpse) return;
	FTreasureChestData InitialRewardData;
	InitialRewardData.UniqueId = ChestId;
	InitialRewardData.bOpened = false;
	InitialRewardData.bDepleted = !bHasItemReward;
	if (bHasItemReward)
	{
		UInventorySubsystem* InventorySubsystem = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
		const int64 MaxStack = InventorySubsystem
			? InventorySubsystem->GetItemMaxStack(Definition->Reward.ItemId) : 0;
		int64 Remaining = Definition->Reward.ItemCount;
		int32 Slot = 0;
		while (Remaining > 0)
		{
			FItemData& RewardItem = InitialRewardData.ItemDatas.AddDefaulted_GetRef();
			RewardItem.Slot = Slot++;
			RewardItem.ItemId = Definition->Reward.ItemId;
			RewardItem.Count = MaxStack > 0 ? FMath::Min(Remaining, MaxStack) : Remaining;
			Remaining -= RewardItem.Count;
		}
	}
	Corpse->Server_InitializeCorpse(ChestId, InitialRewardData, Definition->Presentation);
	Corpse->FinishSpawning(Transform);
	RestoredCorpses.Add(Spawn.SpawnId, Corpse);
}

bool UMonsterSubsystem::CleanupMonsterCorpse(const FName SpawnId)
{
	const FString ChestId = MakeRewardChestId(SpawnId);
	if (ChestId.IsEmpty()) return true;
	const FMonsterSpawnDefinition* Spawn = FindSpawn(SpawnId);
	const FMonsterDefinition* Definition = Spawn ? FindDefinition(Spawn->MonsterId) : nullptr;
	const bool bHasItemReward = Definition && !Definition->Reward.ItemId.IsEmpty()
		&& Definition->Reward.ItemCount > 0;
	if (bHasItemReward)
	{
		UTreasureChestSubsystem* ChestSubsystem = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>() : nullptr;
		if (!ChestSubsystem || !ChestSubsystem->Server_RemoveChest(ChestId))
		{
			return false;
		}
	}
	if (TWeakObjectPtr<AMonsterCharacter>* Dead = DeadMonsters.Find(SpawnId))
	{
		if (AMonsterCharacter* Monster = Dead->Get()) Monster->Destroy();
		DeadMonsters.Remove(SpawnId);
	}
	if (TWeakObjectPtr<AMonsterCorpseActor>* Corpse = RestoredCorpses.Find(SpawnId))
	{
		if (AMonsterCorpseActor* Actor = Corpse->Get()) Actor->Destroy();
		RestoredCorpses.Remove(SpawnId);
	}
	return true;
}

void UMonsterSubsystem::ScheduleRespawn(const FMonsterSpawnDefinition& Spawn, const int64 RespawnUnixSeconds)
{
	if (RespawnUnixSeconds <= 0) return;
	PendingRespawnUnixSeconds.Add(Spawn.SpawnId, RespawnUnixSeconds);
	RuntimeSaveData.FindOrAdd(Spawn.SpawnId).SpawnId = Spawn.SpawnId;
	RuntimeSaveData[Spawn.SpawnId].MonsterId = Spawn.MonsterId;
	RuntimeSaveData[Spawn.SpawnId].bAlive = false;
	RuntimeSaveData[Spawn.SpawnId].NextRespawnUnixSeconds = RespawnUnixSeconds;
	MarkWorldDirty();
}

void UMonsterSubsystem::TickRespawns()
{
	if (!IsServerWorld(GetWorld()) || !bWorldSaveReady) return;
	const int64 Now = NowUnixSeconds();
	TArray<FName> Ready;
	for (const TPair<FName, int64>& Pair : PendingRespawnUnixSeconds)
		if (Pair.Value <= Now) Ready.Add(Pair.Key);
	for (const FName SpawnId : Ready)
	{
		if (const FMonsterSpawnDefinition* Spawn = FindSpawn(SpawnId))
		{
			if (!CleanupMonsterCorpse(SpawnId))
			{
				PendingRespawnUnixSeconds[SpawnId] = Now + 1;
				continue;
			}
			PendingRespawnUnixSeconds.Remove(SpawnId);
			SpawnConfiguredMonster(*Spawn);
		}
	}
	if (!Ready.IsEmpty()) Server_SaveMonsterWorldState();
}

bool UMonsterSubsystem::Server_RefreshAllMonsterSpawns()
{
	if (!IsServerWorld(GetWorld()) || !bWorldSaveReady) return false;
	const UMonsterSettings* Settings = UMonsterSettings::Get();
	if (!Settings) return false;
	bool bAllSucceeded = true;
	for (const FMonsterSpawnDefinition& Spawn : Settings->SpawnDefinitions)
	{
		if (Spawn.bEnabled && !Server_RefreshMonsterSpawn(Spawn.SpawnId)) bAllSucceeded = false;
	}
	return bAllSucceeded;
}

bool UMonsterSubsystem::Server_RefreshMonsterSpawn(const FName SpawnId)
{
	if (!IsServerWorld(GetWorld()) || !bWorldSaveReady) return false;
	const FMonsterSpawnDefinition* Spawn = FindSpawn(SpawnId);
	if (!Spawn || !Spawn->bEnabled) return false;
	if (!CleanupMonsterCorpse(SpawnId)) return false;
	if (TWeakObjectPtr<AMonsterCharacter>* Existing = ActiveMonsters.Find(SpawnId))
	{
		if (AMonsterCharacter* Monster = Existing->Get())
		{
			SuppressedRemovalRespawns.Add(SpawnId);
			if (!Monster->Destroy())
			{
				SuppressedRemovalRespawns.Remove(SpawnId);
				return false;
			}
		}
		ActiveMonsters.Remove(SpawnId);
	}
	PendingRespawnUnixSeconds.Remove(SpawnId);
	SpawnConfiguredMonster(*Spawn);
	return ActiveMonsters.Contains(SpawnId);
}

bool UMonsterSubsystem::Server_ForceRespawnMonster(const FName SpawnId)
{
	if (!IsServerWorld(GetWorld()) || !bWorldSaveReady) return false;
	return Server_RefreshMonsterSpawn(SpawnId);
}

bool UMonsterSubsystem::Server_SaveMonsterWorldState()
{
	if (!PrepareMonsterWorldState()) return false;
	const uint64 SavedWorldRevision = WorldDataRevision;
	ServerSaveGame(FUniqueNetIdRepl(), [this, SavedWorldRevision](const bool bSucceeded)
	{
		if (bSucceeded && WorldDataRevision == SavedWorldRevision) bWorldDirty = false;
	});
	return true;
}

bool UMonsterSubsystem::PrepareMonsterWorldState()
{
	if (!IsServerWorld(GetWorld()) || !bWorldSaveReady) return false;
	for (const TPair<FName, TWeakObjectPtr<AMonsterCharacter>>& Pair : ActiveMonsters)
	{
		if (AMonsterCharacter* Monster = Pair.Value.Get()) SaveSnapshotForMonster(Monster, !Monster->GetMonsterAttributes()->IsDead(), 0);
	}
	if (UMonsterWorldSaveGame* SaveGame = GetSaveGame<UMonsterWorldSaveGame>(FUniqueNetIdRepl()))
	{
		SaveGame->Spawns.Reset();
		for (const TPair<FName, FMonsterWorldSaveData>& Pair : RuntimeSaveData)
		{
			const FMonsterSpawnDefinition* Spawn = FindSpawn(Pair.Key);
			if (Spawn && Spawn->bEnabled && Spawn->bPersistState) SaveGame->Spawns.Add(Pair.Key, Pair.Value);
		}
	}
	else
	{
		return false;
	}
	return true;
}

void UMonsterSubsystem::MarkWorldDirty()
{
	++WorldDataRevision;
	bWorldDirty = true;
	MarkSaveDataChanged(FUniqueNetIdRepl());
}

void UMonsterSubsystem::SaveSnapshotForMonster(AMonsterCharacter* Monster, const bool bAlive,
	const int64 NextRespawnUnixSeconds)
{
	if (!Monster || Monster->GetSpawnId().IsNone()) return;
	FMonsterWorldSaveData& Data = RuntimeSaveData.FindOrAdd(Monster->GetSpawnId());
	Data.SpawnId = Monster->GetSpawnId();
	Data.MonsterId = Monster->GetMonsterId();
	Data.Transform = Monster->GetActorTransform();
	Data.bAlive = bAlive;
	Data.NextRespawnUnixSeconds = NextRespawnUnixSeconds;
	Data.bCorpseActive = !bAlive;
	Data.CorpseTransform = !bAlive ? Monster->GetActorTransform() : FTransform::Identity;
	Data.CurrentAttributes.Reset();
	const FMonsterDefinition* Definition = FindDefinition(Monster->GetMonsterId());
	if (Definition && Definition->bPersistCurrentAttributes && Monster->GetMonsterAttributes())
	{
		Monster->GetMonsterAttributes()->GetCurrentAttributeSnapshot(Data.CurrentAttributes);
	}
}

void UMonsterSubsystem::NotifyMonsterDied(AMonsterCharacter* Monster)
{
	if (!IsServerWorld(GetWorld()) || !Monster) return;
	const FMonsterSpawnDefinition* Spawn = FindSpawn(Monster->GetSpawnId());
	const float RespawnDelay = Spawn && Spawn->RespawnDelayOverride >= 0.0f
		? Spawn->RespawnDelayOverride : (Spawn ? Spawn->DefaultRespawnDelay : 30.0f);
	const int64 RespawnAt = NowUnixSeconds() + FMath::CeilToInt64(FMath::Max(0.0f, RespawnDelay));
	if (TWeakObjectPtr<AMonsterCharacter>* Existing = ActiveMonsters.Find(Monster->GetSpawnId());
		Existing && Existing->Get() == Monster)
	{
		ActiveMonsters.Remove(Monster->GetSpawnId());
	}
	if (Spawn)
	{
		Monster->Server_InitializeRewardChest(MakeRewardChestId(Monster->GetSpawnId()));
		DeadMonsters.Add(Monster->GetSpawnId(), Monster);
		SaveSnapshotForMonster(Monster, false, RespawnAt);
		if (FMonsterWorldSaveData* Data = RuntimeSaveData.Find(Monster->GetSpawnId()))
		{
			Data->bCorpseActive = true;
			Data->CorpseTransform = Monster->GetActorTransform();
		}
		ScheduleRespawn(*Spawn, RespawnAt);
	}
	MarkWorldDirty();
	Server_SaveMonsterWorldState();
	OnMonsterSpawnStateChanged.Broadcast(Monster->GetSpawnId());
}

void UMonsterSubsystem::NotifyMonsterAttributesChanged(AMonsterCharacter* Monster)
{
	if (!IsServerWorld(GetWorld()) || !Monster || Monster->GetMonsterId().IsNone()) return;
	SaveSnapshotForMonster(Monster, !Monster->GetMonsterAttributes()->IsDead(), 0);
	MarkWorldDirty();
}

void UMonsterSubsystem::NotifyMonsterRemoved(AMonsterCharacter* Monster, const EEndPlayReason::Type EndPlayReason)
{
	if (!IsServerWorld(GetWorld()) || !Monster) return;
	if (TWeakObjectPtr<AMonsterCharacter>* Existing = ActiveMonsters.Find(Monster->GetSpawnId());
		Existing && Existing->Get() == Monster)
	{
		ActiveMonsters.Remove(Monster->GetSpawnId());
	}
	DeadMonsters.Remove(Monster->GetSpawnId());
	if (SuppressedRemovalRespawns.Remove(Monster->GetSpawnId()) > 0) return;
	if (EndPlayReason == EEndPlayReason::Destroyed && !Monster->GetMonsterAttributes()->IsDead())
	{
		if (const FMonsterSpawnDefinition* Spawn = FindSpawn(Monster->GetSpawnId()))
		{
			const float RespawnDelay = Spawn->RespawnDelayOverride >= 0.0f
				? Spawn->RespawnDelayOverride : Spawn->DefaultRespawnDelay;
			const int64 RespawnAt = NowUnixSeconds()
				+ FMath::CeilToInt64(FMath::Max(0.0f, RespawnDelay));
			SaveSnapshotForMonster(Monster, false, RespawnAt);
			ScheduleRespawn(*Spawn, RespawnAt);
			Server_SaveMonsterWorldState();
			OnMonsterSpawnStateChanged.Broadcast(Monster->GetSpawnId());
		}
	}
}

bool UMonsterSubsystem::IsSpawnActive(const FName SpawnId) const
{
	const TWeakObjectPtr<AMonsterCharacter>* Found = ActiveMonsters.Find(SpawnId);
	return Found && Found->IsValid() && !Found->Get()->GetMonsterAttributes()->IsDead();
}

float UMonsterSubsystem::GetRespawnRemainingSeconds(const FName SpawnId) const
{
	const int64* At = PendingRespawnUnixSeconds.Find(SpawnId);
	return At ? FMath::Max(0.0, static_cast<double>(*At - NowUnixSeconds())) : 0.0f;
}

TArray<FMonsterRuntimeSnapshot> UMonsterSubsystem::GetMonsterSnapshots() const
{
	TArray<FMonsterRuntimeSnapshot> Result;
	for (const TPair<FName, TWeakObjectPtr<AMonsterCharacter>>& Pair : ActiveMonsters)
	{
		if (const AMonsterCharacter* Monster = Pair.Value.Get())
		{
			FMonsterRuntimeSnapshot& Snapshot = Result.AddDefaulted_GetRef();
			Snapshot.SpawnId = Monster->GetSpawnId();
			Snapshot.MonsterId = Monster->GetMonsterId();
			Snapshot.AIState = Monster->GetMonsterRuntime()->GetAIState();
			Snapshot.bAlive = !Monster->GetMonsterAttributes()->IsDead();
			Snapshot.Transform = Monster->GetActorTransform();
		}
	}
	for (const TPair<FName, int64>& Pair : PendingRespawnUnixSeconds)
	{
		FMonsterRuntimeSnapshot& Snapshot = Result.AddDefaulted_GetRef();
		Snapshot.SpawnId = Pair.Key;
		if (const FMonsterSpawnDefinition* Spawn = FindSpawn(Pair.Key)) Snapshot.MonsterId = Spawn->MonsterId;
		Snapshot.NextRespawnUnixSeconds = Pair.Value;
	}
	return Result;
}

void UMonsterSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	// 位置和非致命属性变化不会逐帧标脏；退出时始终抓取一次权威快照。
	for (const TPair<FName, TWeakObjectPtr<AMonsterCharacter>>& Pair : ActiveMonsters)
	{
		if (AMonsterCharacter* Monster = Pair.Value.Get())
			SaveSnapshotForMonster(Monster, !Monster->GetMonsterAttributes()->IsDead(), 0);
	}
	UMonsterWorldSaveGame* SaveGame = GetSaveGame<UMonsterWorldSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame)
	{
		if (Server) Server->CompletePlayerSave(UserId, MonsterWorldSaveParticipant, false);
		return;
	}
	SaveGame->Spawns.Reset();
	for (const TPair<FName, FMonsterWorldSaveData>& Pair : RuntimeSaveData)
	{
		const FMonsterSpawnDefinition* Spawn = FindSpawn(Pair.Key);
		if (Spawn && Spawn->bEnabled && Spawn->bPersistState) SaveGame->Spawns.Add(Pair.Key, Pair.Value);
	}
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame, [this, UserId](const bool bSucceeded)
	{
		if (bSucceeded && !HasUncommittedSaveData(FUniqueNetIdRepl())) bWorldDirty = false;
		if (UServerSubsystem* CurrentServer = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
		{
			CurrentServer->CompletePlayerSave(UserId, MonsterWorldSaveParticipant, bSucceeded);
		}
	});
}
