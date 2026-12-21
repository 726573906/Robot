#include "MiningSubsystem.h"

#include "MiningBuilding.h"
#include "SaveGame/MiningSaveGame.h"
#include "Robot/Modules/Buildings/SaveGame/BuildingDataSaveGame.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/RobotLogChannels.h"
#include "TimerManager.h"

namespace
{
	const FName MiningSaveParticipant(TEXT("Mining"));

	/** 各类 1 秒重试的统一上限；耗尽后释放运行态锁并保留持久化状态等待下次登录。 */
	constexpr int32 MaxMiningRetryAttempts = 60;

	/** 与建筑和合成一致的服务器世界运行时间；服务器离线期间不推进生产。 */
	int64 GetMiningNow(const UGameInstance* GameInstance)
	{
		const UBuildingManagerSubsystem* Manager = GameInstance ? GameInstance->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
		return Manager ? Manager->GetNow() : FDateTime::UtcNow().ToUnixTimestamp();
	}

	FString GetMiningBuildingId(const UMiningBuildingComponent* Component)
	{
		const ABaseBuilding* Building = Component ? Cast<ABaseBuilding>(Component->GetOwner()) : nullptr;
		return Building ? Building->GetUniqueId() : FString();
	}
}

void UMiningSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UMiningSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerPlayerReady.RemoveAll(this);
	}
	ClearAllMiningRetries();
	RegisteredComponents.Reset();
	PendingComponents.Reset();
	PendingLoadPlayers.Reset();
	ActiveClaims.Reset();
	PendingStateSaveIds.Reset();
	PreparingRemovalIds.Reset();
	bRemovalFinalizationInFlight = false;
	bWorldRemovalReconciled = false;
	Super::Deinitialize();
}

int32 UMiningSubsystem::NextMiningRetryCount(const FString& Key)
{
	int32& Count = RetryCounts.FindOrAdd(Key);
	return ++Count;
}

void UMiningSubsystem::ClearMiningRetry(const FString& Key)
{
	if (FTimerHandle* Timer = RetryTimers.Find(Key))
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(*Timer);
		}
		RetryTimers.Remove(Key);
	}
	RetryCounts.Remove(Key);
}

void UMiningSubsystem::ClearAllMiningRetries()
{
	if (UWorld* World = GetWorld())
	{
		for (TPair<FString, FTimerHandle>& Pair : RetryTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
	}
	RetryTimers.Reset();
	RetryCounts.Reset();
}

FString UMiningSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid()) return Super::GetSaveOwnerKey(UserId);
	const UWorldContextSubsystem* WorldContext = GetGameInstance() ? GetGameInstance()->GetSubsystem<UWorldContextSubsystem>() : nullptr;
	const FString Namespace = WorldContext ? WorldContext->GetWorldSaveNamespace() : FString();
	return Namespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *Namespace);
}

ERobotSaveScope UMiningSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString UMiningSubsystem::GetSlotName() const
{
	return TEXT("Service.Mining");
}

TSubclassOf<UBaseSaveGame> UMiningSubsystem::GetSaveGameClass()
{
	return UMiningSaveGame::StaticClass();
}

void UMiningSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(MiningSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UMiningSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UMiningSubsystem::OnServerQuitGame);
	Server->OnServerPlayerReady.AddDynamic(this, &UMiningSubsystem::OnServerPlayerReady);
}

void UMiningSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid()) return;
	// 新一轮登录为有界重试提供新预算；上一会话超限后保留的持久化状态在这里继续收敛。
	ClearAllMiningRetries();
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		CompletePendingLoads(true);
		return;
	}
	if (bWorldLoadInProgress) return;
	bWorldLoadInProgress = true;
	const FUniqueNetIdRepl WorldSaveId;
	Server_LoadSaveGame(WorldSaveId, [this, WorldSaveId](const bool bLoaded, UBaseSaveGame* SaveObject)
	{
		bWorldLoadInProgress = false;
		bWorldSaveReady = bLoaded && Cast<UMiningSaveGame>(SaveObject) != nullptr
			&& GetSaveGame<UMiningSaveGame>(WorldSaveId) != nullptr;
		if (bWorldSaveReady)
		{
			RegisterPendingComponents();
		}
		CompletePendingLoads(bWorldSaveReady);
	});
}

void UMiningSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldSaveId;
	ServerSaveGame(WorldSaveId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, MiningSaveParticipant, bSucceeded);
		}
	});
}

void UMiningSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const TMap<FString, FUniqueNetIdRepl> Players = PendingLoadPlayers;
	PendingLoadPlayers.Reset();
	if (!Server) return;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		Server->CompletePlayerLoad(Pair.Value, MiningSaveParticipant, bSucceeded);
	}
}

void UMiningSubsystem::RegisterPendingComponents()
{
	TArray<TWeakObjectPtr<UMiningBuildingComponent>> Components;
	for (const TWeakObjectPtr<UMiningBuildingComponent>& PendingComponent : PendingComponents)
	{
		Components.Add(PendingComponent);
	}
	PendingComponents.Reset();
	for (const TWeakObjectPtr<UMiningBuildingComponent>& WeakComponent : Components)
	{
		if (WeakComponent.IsValid()) RegisterMiningComponent(WeakComponent.Get());
	}
}

void UMiningSubsystem::RegisterMiningComponent(UMiningBuildingComponent* Component)
{
	const FString BuildingId = GetMiningBuildingId(Component);
	if (!Component || !Component->GetOwner() || !Component->GetOwner()->HasAuthority() || BuildingId.IsEmpty())
	{
		if (Component) PendingComponents.Add(Component);
		return;
	}
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	if (!bWorldSaveReady || !SaveGame || PendingStateSaveIds.Contains(BuildingId))
	{
		PendingComponents.Add(Component);
		return;
	}
	FString ConfigurationError;
	if (!Component->ValidateConfiguration(ConfigurationError))
	{
		UE_LOG(LogRobot, Error, TEXT("矿机配置无效：BuildingUniqueId=%s Error=%s"), *BuildingId, *ConfigurationError);
		PendingComponents.Remove(Component);
		return;
	}
	if (SaveGame->PendingRemovalBuildingIds.Contains(BuildingId))
	{
		// 建筑存档就绪后会决定继续删除或回滚标记；此时保留组件以便回滚后重新注册。
		PendingComponents.Add(Component);
		return;
	}
	RegisteredComponents.Add(BuildingId, Component);
	PendingComponents.Remove(Component);
	FMiningBuildingState* State = SaveGame->Buildings.Find(BuildingId);
	if (!State)
	{
		const FMineralExtractionRule* DefaultRule = Component->FindRule(Component->DefaultMineralType);
		if (!DefaultRule)
		{
			for (const TPair<FName, FMineralExtractionRule>& Pair : Component->MineralRules)
			{
				if (Pair.Value.IsValid() && Pair.Key == Pair.Value.MineralType)
				{
					DefaultRule = &Pair.Value;
					break;
				}
			}
		}
		if (!DefaultRule) return;
		int32 ItemValue = 0;
		FBuildingData BuildingData;
		if (UBuildingManagerSubsystem* Manager = GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>())
		{
			Manager->GetBuildingDataByUniqueId(BuildingId, BuildingData, ItemValue);
		}
		if (ItemValue <= 0)
		{
			UE_LOG(LogRobot, Error, TEXT("新矿机的建筑道具 Value 必须配置为大于零的初始耐久：BuildingUniqueId=%s"), *BuildingId);
			RegisteredComponents.Remove(BuildingId);
			return;
		}
		FMiningBuildingState NewState;
		NewState.BuildingUniqueId = BuildingId;
		NewState.MineralType = DefaultRule->MineralType;
		NewState.LastUpdateUnixSeconds = GetMiningNow(GetGameInstance());
		NewState.Durability = FMath::Clamp(ItemValue, 0, FMath::Max(1, Component->MaxDurability));
		SaveGame->Buildings.Add(BuildingId, NewState);
		PendingStateSaveIds.Add(BuildingId);
		const TWeakObjectPtr<UMiningSubsystem> WeakThis(this);
		const TWeakObjectPtr<UMiningBuildingComponent> WeakComponent(Component);
		Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
			[WeakThis, WeakComponent, BuildingId](const bool bSaved)
		{
			UMiningSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem) return;
			Subsystem->PendingStateSaveIds.Remove(BuildingId);
			UMiningSaveGame* CurrentSave = Subsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
			const FString RegisterRetryKey = FString::Printf(TEXT("Register_%s"), *BuildingId);
			if (!bSaved || !CurrentSave)
			{
				if (CurrentSave) CurrentSave->Buildings.Remove(BuildingId);
				Subsystem->RegisteredComponents.Remove(BuildingId);
				if (WeakComponent.IsValid())
				{
					Subsystem->PendingComponents.Add(WeakComponent);
					if (Subsystem->NextMiningRetryCount(RegisterRetryKey) >= MaxMiningRetryAttempts)
					{
						// 达到上限：释放运行态注册锁，持久化状态保留，等待下次登录重试。
						Subsystem->PendingComponents.Remove(WeakComponent);
						Subsystem->ClearMiningRetry(RegisterRetryKey);
						UE_LOG(LogRobot, Error,
							TEXT("矿机初始状态落盘连续 %d 次失败，已放弃本次注册等待下次登录。BuildingUniqueId=%s"),
							MaxMiningRetryAttempts, *BuildingId);
						return;
					}
					if (UWorld* World = Subsystem->GetWorld())
					{
						FTimerHandle& RetryHandle = Subsystem->RetryTimers.FindOrAdd(RegisterRetryKey);
						World->GetTimerManager().ClearTimer(RetryHandle);
						World->GetTimerManager().SetTimer(RetryHandle,
							FTimerDelegate::CreateWeakLambda(Subsystem,
								[Subsystem]() { Subsystem->RegisterPendingComponents(); }), 1.0f, false);
					}
				}
				return;
			}
			Subsystem->ClearMiningRetry(RegisterRetryKey);
			const FMiningBuildingState* PersistedState = CurrentSave->Buildings.Find(BuildingId);
			UMiningBuildingComponent* CurrentComponent = WeakComponent.Get();
			if (!PersistedState || !CurrentComponent) return;
			if (UBuildingManagerSubsystem* Manager = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr)
			{
				Manager->SetBuildingItemValue(BuildingId, PersistedState->Durability);
			}
			CurrentComponent->Server_ApplyState(*PersistedState);
		});
		return;
	}
	if (Component->FindRule(State->MineralType))
	{
		// 矿机世界状态是耐久的恢复依据；服务器重启后把它重新写回建筑道具实例值。
		if (UBuildingManagerSubsystem* Manager = GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>())
		{
			Manager->SetBuildingItemValue(BuildingId, State->Durability);
		}
		Component->Server_ApplyState(*State);
	}
}

void UMiningSubsystem::UnregisterMiningComponent(UMiningBuildingComponent* Component)
{
	const FString BuildingId = GetMiningBuildingId(Component);
	if (!BuildingId.IsEmpty()) RegisteredComponents.Remove(BuildingId);
	PendingComponents.Remove(Component);
}

bool UMiningSubsystem::RefreshAccruedOutput(UMiningBuildingComponent* Component, FMiningBuildingState& State) const
{
	const FMineralExtractionRule* Rule = Component ? Component->FindRule(State.MineralType) : nullptr;
	if (!Rule || State.Durability <= 0) return false;
	const int64 Now = GetMiningNow(GetGameInstance());
	if (State.LastUpdateUnixSeconds <= 0)
	{
		State.LastUpdateUnixSeconds = Now;
		return true;
	}
	const int64 Cycles = FMath::Max<int64>(0, Now - State.LastUpdateUnixSeconds) / Rule->ProductionSeconds;
	if (Cycles <= 0) return false;
	const int64 Added = Cycles > MAX_int64 / Rule->AmountPerCycle ? MAX_int64 : Cycles * Rule->AmountPerCycle;
	const int64 Accrued = Added > MAX_int64 - State.PendingOutputCount ? MAX_int64 : State.PendingOutputCount + Added;
	const int64 DurabilityLimit = State.Durability / Rule->DurabilityCostPerItem;
	State.PendingOutputCount = FMath::Clamp<int64>(Accrued, 0, DurabilityLimit);
	State.LastUpdateUnixSeconds += Cycles * Rule->ProductionSeconds;
	return true;
}

int64 UMiningSubsystem::GetEstimatedPendingOutput(const UMiningBuildingComponent* Component) const
{
	const FString BuildingId = GetMiningBuildingId(Component);
	const UMiningSaveGame* SaveGame = const_cast<UMiningSubsystem*>(this)->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	const FMiningBuildingState* State = SaveGame ? SaveGame->Buildings.Find(BuildingId) : nullptr;
	if (!Component || !State) return 0;
	FMiningBuildingState Estimated = *State;
	RefreshAccruedOutput(const_cast<UMiningBuildingComponent*>(Component), Estimated);
	return FMath::Max<int64>(0, Estimated.PendingOutputCount);
}

bool UMiningSubsystem::HasPendingClaimForBuilding(const UMiningSaveGame* SaveGame, const FString& BuildingUniqueId)
{
	if (!SaveGame || BuildingUniqueId.IsEmpty()) return false;
	for (const TPair<FString, FMiningClaimJournal>& Pair : SaveGame->PendingClaims)
	{
		if (Pair.Value.BuildingUniqueId == BuildingUniqueId)
		{
			return true;
		}
	}
	return false;
}

void UMiningSubsystem::PersistPendingRemovalMarker(const FString& BuildingUniqueId)
{
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame || BuildingUniqueId.IsEmpty()
		|| !SaveGame->PendingRemovalBuildingIds.Contains(BuildingUniqueId))
	{
		PreparingRemovalIds.Remove(BuildingUniqueId);
		return;
	}
	const TWeakObjectPtr<UMiningSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, BuildingUniqueId](const bool bSaved)
	{
		UMiningSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		if (!bSaved)
		{
			Subsystem->SchedulePendingRemovalMarkerRetry(BuildingUniqueId);
			return;
		}
		Subsystem->PreparingRemovalIds.Remove(BuildingUniqueId);
		Subsystem->ClearMiningRetry(FString::Printf(TEXT("RemovalMarker_%s"), *BuildingUniqueId));
		Subsystem->bWorldRemovalReconciled = false;
		Subsystem->ScheduleRemovalReconciliationRetry();
	});
}

void UMiningSubsystem::SchedulePendingRemovalMarkerRetry(const FString& BuildingUniqueId)
{
	if (!GetWorld() || BuildingUniqueId.IsEmpty()) return;
	const FString RetryKey = FString::Printf(TEXT("RemovalMarker_%s"), *BuildingUniqueId);
	if (NextMiningRetryCount(RetryKey) >= MaxMiningRetryAttempts)
	{
		// 达到上限：释放运行态拆除锁，拆除标记仍留在存档快照中，等待下次登录继续处理。
		PreparingRemovalIds.Remove(BuildingUniqueId);
		ClearMiningRetry(RetryKey);
		UE_LOG(LogRobot, Error,
			TEXT("矿机拆除标记落盘连续 %d 次失败，已释放运行态锁等待下次登录。BuildingUniqueId=%s"),
			MaxMiningRetryAttempts, *BuildingUniqueId);
		return;
	}
	FTimerHandle& RetryHandle = RetryTimers.FindOrAdd(RetryKey);
	GetWorld()->GetTimerManager().ClearTimer(RetryHandle);
	GetWorld()->GetTimerManager().SetTimer(RetryHandle, FTimerDelegate::CreateWeakLambda(this,
		[this, BuildingUniqueId]()
	{
		if (PreparingRemovalIds.Contains(BuildingUniqueId))
		{
			PersistPendingRemovalMarker(BuildingUniqueId);
		}
	}), 1.0f, false);
}

void UMiningSubsystem::SchedulePendingRemovalFinalizationRetry()
{
	if (!GetWorld()) return;
	const FString RetryKey(TEXT("RemovalFinalization"));
	if (NextMiningRetryCount(RetryKey) >= MaxMiningRetryAttempts)
	{
		// 达到上限：拆除状态已回滚进存档快照，释放重试等待下次登录继续收敛。
		ClearMiningRetry(RetryKey);
		UE_LOG(LogRobot, Error,
			TEXT("矿机拆除最终落盘连续 %d 次失败，已保留持久化状态等待下次登录。"),
			MaxMiningRetryAttempts);
		return;
	}
	FTimerHandle& RetryHandle = RetryTimers.FindOrAdd(RetryKey);
	GetWorld()->GetTimerManager().ClearTimer(RetryHandle);
	GetWorld()->GetTimerManager().SetTimer(RetryHandle, FTimerDelegate::CreateWeakLambda(this,
		[this]()
	{
		Server_TryFinalizePendingRemovals();
	}), 1.0f, false);
}

void UMiningSubsystem::ScheduleRemovalReconciliationRetry()
{
	if (!GetWorld()) return;
	const FString RetryKey(TEXT("RemovalReconciliation"));
	if (NextMiningRetryCount(RetryKey) >= MaxMiningRetryAttempts)
	{
		// 达到上限：bWorldRemovalReconciled 保持 false，下次登录的 OnServerPlayerReady 会重新核对；
		// 这里只停止本会话的 1 秒轮询，释放定时器运行态。
		ClearMiningRetry(RetryKey);
		UE_LOG(LogRobot, Error,
			TEXT("矿机拆除状态核对连续 %d 次失败，已停止本会话重试等待下次登录。"),
			MaxMiningRetryAttempts);
		return;
	}
	FTimerHandle& RetryHandle = RetryTimers.FindOrAdd(RetryKey);
	GetWorld()->GetTimerManager().ClearTimer(RetryHandle);
	GetWorld()->GetTimerManager().SetTimer(RetryHandle, FTimerDelegate::CreateWeakLambda(this,
		[this]()
	{
		Server_ReconcileRemovedBuildings();
	}), 1.0f, false);
}

void UMiningSubsystem::Server_TryFinalizePendingRemovals()
{
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	UBuildingManagerSubsystem* BuildingManager = GetGameInstance() ? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!SaveGame || bRemovalFinalizationInFlight || !BuildingManager || !BuildingManager->IsFinished()) return;
	TArray<FString> RemovalIds;
	TMap<FString, FMiningBuildingState> RemovedStates;
	for (const FString& BuildingUniqueId : SaveGame->PendingRemovalBuildingIds)
	{
		if (ActiveClaims.Contains(BuildingUniqueId) || PreparingRemovalIds.Contains(BuildingUniqueId)
			|| HasPendingClaimForBuilding(SaveGame, BuildingUniqueId)
			|| BuildingManager->IsBuildingRemovalPending(BuildingUniqueId))
		{
			continue;
		}
		FBuildingData BuildingData;
		int32 ItemValue = 0;
		if (BuildingManager->GetBuildingDataByUniqueId(BuildingUniqueId, BuildingData, ItemValue)) continue;
		RemovalIds.Add(BuildingUniqueId);
		if (const FMiningBuildingState* State = SaveGame->Buildings.Find(BuildingUniqueId))
		{
			RemovedStates.Add(BuildingUniqueId, *State);
		}
	}
	if (RemovalIds.IsEmpty())
	{
		// 没有待清理项即视为最终删除流程已收敛，重置重试预算。
		ClearMiningRetry(TEXT("RemovalFinalization"));
		return;
	}
	for (const FString& BuildingUniqueId : RemovalIds)
	{
		RegisteredComponents.Remove(BuildingUniqueId);
		SaveGame->Buildings.Remove(BuildingUniqueId);
		SaveGame->PendingRemovalBuildingIds.Remove(BuildingUniqueId);
	}
	bRemovalFinalizationInFlight = true;
	const TWeakObjectPtr<UMiningSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, RemovalIds, RemovedStates](const bool bSaved)
	{
		UMiningSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		Subsystem->bRemovalFinalizationInFlight = false;
		if (!bSaved)
		{
			if (UMiningSaveGame* FailedSave = Subsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
			{
				for (const FString& BuildingUniqueId : RemovalIds)
				{
					FailedSave->PendingRemovalBuildingIds.Add(BuildingUniqueId);
					if (const FMiningBuildingState* State = RemovedStates.Find(BuildingUniqueId))
					{
						FailedSave->Buildings.Add(BuildingUniqueId, *State);
					}
				}
			}
			Subsystem->SchedulePendingRemovalFinalizationRetry();
			return;
		}
		Subsystem->ClearMiningRetry(TEXT("RemovalFinalization"));
		Subsystem->Server_TryFinalizePendingRemovals();
	});
}

void UMiningSubsystem::Server_ReconcileRemovedBuildings()
{
	if (bWorldRemovalReconciled) return;
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	UBuildingManagerSubsystem* BuildingManager = GetGameInstance() ? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!bWorldSaveReady || !SaveGame || !BuildingManager || !BuildingManager->IsFinished())
	{
		ScheduleRemovalReconciliationRetry();
		return;
	}
	bWorldRemovalReconciled = true;
	const TSet<FString> PreviousRemovalIds = SaveGame->PendingRemovalBuildingIds;
	TArray<FString> NewlyMissingBuildingIds;
	bool bHasPendingBuildingRemoval = false;
	bool bChanged = false;
	const TArray<FString> PendingRemovalIds = SaveGame->PendingRemovalBuildingIds.Array();
	for (const FString& BuildingUniqueId : PendingRemovalIds)
	{
		if (BuildingManager->IsBuildingRemovalPending(BuildingUniqueId))
		{
			bHasPendingBuildingRemoval = true;
			continue;
		}
		FBuildingData BuildingData;
		int32 ItemValue = 0;
		if (BuildingManager->GetBuildingDataByUniqueId(BuildingUniqueId, BuildingData, ItemValue))
		{
			SaveGame->PendingRemovalBuildingIds.Remove(BuildingUniqueId);
			bChanged = true;
		}
	}
	TArray<FString> MissingBuildingIds;
	for (const TPair<FString, FMiningBuildingState>& Pair : SaveGame->Buildings)
	{
		FBuildingData BuildingData;
		int32 ItemValue = 0;
		if (!BuildingManager->GetBuildingDataByUniqueId(Pair.Key, BuildingData, ItemValue))
		{
			MissingBuildingIds.Add(Pair.Key);
		}
	}
	for (const FString& BuildingUniqueId : MissingBuildingIds)
	{
		if (!SaveGame->PendingRemovalBuildingIds.Contains(BuildingUniqueId))
		{
			SaveGame->PendingRemovalBuildingIds.Add(BuildingUniqueId);
			PreparingRemovalIds.Add(BuildingUniqueId);
			NewlyMissingBuildingIds.Add(BuildingUniqueId);
			bChanged = true;
		}
	}
	if (!bChanged)
	{
		RegisterPendingComponents();
		Server_TryFinalizePendingRemovals();
		if (bHasPendingBuildingRemoval)
		{
			bWorldRemovalReconciled = false;
			ScheduleRemovalReconciliationRetry();
		}
		else
		{
			ClearMiningRetry(TEXT("RemovalReconciliation"));
		}
		return;
	}
	bRemovalFinalizationInFlight = true;
	const TWeakObjectPtr<UMiningSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, PreviousRemovalIds, NewlyMissingBuildingIds, bHasPendingBuildingRemoval](const bool bSaved)
	{
		UMiningSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		Subsystem->bRemovalFinalizationInFlight = false;
		for (const FString& BuildingUniqueId : NewlyMissingBuildingIds)
		{
			Subsystem->PreparingRemovalIds.Remove(BuildingUniqueId);
		}
		if (!bSaved)
		{
			if (UMiningSaveGame* FailedSave = Subsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
			{
				FailedSave->PendingRemovalBuildingIds = PreviousRemovalIds;
			}
			Subsystem->bWorldRemovalReconciled = false;
			Subsystem->ScheduleRemovalReconciliationRetry();
			return;
		}
		Subsystem->RegisterPendingComponents();
		Subsystem->Server_TryFinalizePendingRemovals();
		if (bHasPendingBuildingRemoval)
		{
			Subsystem->bWorldRemovalReconciled = false;
			Subsystem->ScheduleRemovalReconciliationRetry();
		}
		else
		{
			Subsystem->ClearMiningRetry(TEXT("RemovalReconciliation"));
		}
	});
}

bool UMiningSubsystem::CanDismantleMiningBuilding(const UMiningBuildingComponent* Component) const
{
	const FString BuildingId = GetMiningBuildingId(Component);
	const UMiningSaveGame* SaveGame = const_cast<UMiningSubsystem*>(this)->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	if (!Component || BuildingId.IsEmpty() || !SaveGame || ActiveClaims.Contains(BuildingId)
		|| PendingStateSaveIds.Contains(BuildingId) || SaveGame->PendingRemovalBuildingIds.Contains(BuildingId))
	{
		return false;
	}
	return !HasPendingClaimForBuilding(SaveGame, BuildingId)
		&& GetEstimatedPendingOutput(Component) <= 0;
}

bool UMiningSubsystem::Server_SelectMineral(UMiningBuildingComponent* Component, const FName MineralType)
{
	const FString BuildingId = GetMiningBuildingId(Component);
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	FMiningBuildingState* State = SaveGame ? SaveGame->Buildings.Find(BuildingId) : nullptr;
	if (!Component || !State || !Component->FindRule(MineralType) || ActiveClaims.Contains(BuildingId)
		|| PendingStateSaveIds.Contains(BuildingId)
		|| HasPendingClaimForBuilding(SaveGame, BuildingId) || SaveGame->PendingRemovalBuildingIds.Contains(BuildingId))
	{
		return false;
	}
	RefreshAccruedOutput(Component, *State);
	if (State->PendingOutputCount > 0) return false;
	const FMiningBuildingState PreviousState = *State;
	State->MineralType = MineralType;
	State->LastUpdateUnixSeconds = GetMiningNow(GetGameInstance());
	Component->Server_ApplyState(*State);
	PendingStateSaveIds.Add(BuildingId);
	const TWeakObjectPtr<UMiningSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiningBuildingComponent> WeakComponent(Component);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, WeakComponent, BuildingId, PreviousState](const bool bSaved)
	{
		UMiningSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		Subsystem->PendingStateSaveIds.Remove(BuildingId);
		if (bSaved) return;
		if (UMiningSaveGame* CurrentSave = Subsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
		{
			CurrentSave->Buildings.Add(BuildingId, PreviousState);
		}
		if (UMiningBuildingComponent* CurrentComponent = WeakComponent.Get())
		{
			CurrentComponent->Server_ApplyState(PreviousState);
		}
	});
	return true;
}

void UMiningSubsystem::Server_ClaimMinerals(ARobotPlayerState* PlayerState, UMiningBuildingComponent* Component, const int32 InventorySlot, const FMiningOperationCallback& Callback)
{
	const FString BuildingId = GetMiningBuildingId(Component);
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	FMiningBuildingState* State = SaveGame ? SaveGame->Buildings.Find(BuildingId) : nullptr;
	const FMineralExtractionRule* Rule = State && Component ? Component->FindRule(State->MineralType) : nullptr;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!PlayerState || !PlayerState->CanPerformGameplayActions() || !UserId.IsValid()
		|| !Component || !Component->Server_IsWithinAccessRange(PlayerState->GetPawn())
		|| InventorySlot < 0 || !State || !Rule || !InventorySubsystem || ActiveClaims.Contains(BuildingId)
		|| PendingStateSaveIds.Contains(BuildingId)
		|| HasPendingClaimForBuilding(SaveGame, BuildingId) || SaveGame->PendingRemovalBuildingIds.Contains(BuildingId))
	{
		if (Callback) Callback(false, State ? State->MineralType : NAME_None, 0);
		return;
	}
	RefreshAccruedOutput(Component, *State);
	const int64 DurabilityLimit = State->Durability / Rule->DurabilityCostPerItem;
	const int64 ClaimCount = FMath::Min3(State->PendingOutputCount, Rule->MaxClaimPerRequest, DurabilityLimit);
	if (ClaimCount <= 0)
	{
		Component->Server_ApplyState(*State);
		if (Callback) Callback(false, State->MineralType, 0);
		return;
	}
	FMiningClaimJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.UserId = UserId;
	Journal.BuildingUniqueId = BuildingId;
	Journal.InventorySlot = InventorySlot;
	Journal.ResultItemId = Rule->ResultItemId;
	Journal.ResultItemValue = Rule->ResultItemValue;
	Journal.ClaimCount = ClaimCount;
	Journal.DurabilityCostPerItem = Rule->DurabilityCostPerItem;
	Journal.OriginalState = *State;
	SaveGame->PendingClaims.Add(Journal.TransactionId, Journal);
	ActiveClaims.Add(BuildingId);
	const TWeakObjectPtr<UMiningSubsystem> WeakThis(this);
	const TWeakObjectPtr<UMiningBuildingComponent> WeakComponent(Component);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, WeakComponent, Journal, Callback](const bool bPrepared)
	{
		UMiningSubsystem* Subsystem = WeakThis.Get();
		UMiningSaveGame* CurrentSave = Subsystem ? Subsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()) : nullptr;
		UInventorySubsystem* CurrentInventory = Subsystem && Subsystem->GetGameInstance() ? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
		if (!Subsystem || !CurrentSave || !CurrentInventory || !bPrepared)
		{
			if (CurrentSave) CurrentSave->PendingClaims.Remove(Journal.TransactionId);
			if (Subsystem)
			{
				Subsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
				Subsystem->Server_TryFinalizePendingRemovals();
			}
			if (Callback) Callback(false, Journal.OriginalState.MineralType, 0);
			return;
		}
		CurrentInventory->ApplyInventoryTransaction(Journal.UserId, Journal.TransactionId,
			Journal.InventorySlot, Journal.ResultItemId, Journal.ClaimCount, Journal.ResultItemValue,
			[WeakThis, WeakComponent, Journal, Callback](const bool bInventorySaved)
		{
			UMiningSubsystem* TransactionSubsystem = WeakThis.Get();
			UMiningSaveGame* TransactionSave = TransactionSubsystem ? TransactionSubsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()) : nullptr;
			FMiningBuildingState* CurrentState = TransactionSave ? TransactionSave->Buildings.Find(Journal.BuildingUniqueId) : nullptr;
			if (!TransactionSubsystem || !TransactionSave || !CurrentState)
			{
				if (TransactionSubsystem)
				{
					TransactionSubsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
					TransactionSubsystem->Server_TryFinalizePendingRemovals();
				}
				if (Callback) Callback(false, Journal.OriginalState.MineralType, 0);
				return;
			}
			if (!bInventorySaved)
			{
				TransactionSave->PendingClaims.Remove(Journal.TransactionId);
				TransactionSubsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
				TransactionSubsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), TransactionSave,
					[WeakThis, Journal](const bool bSaved)
				{
					if (UMiningSubsystem* SavedSubsystem = WeakThis.Get())
					{
						if (!bSaved)
						{
							if (UMiningSaveGame* FailedSave = SavedSubsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
							{
								FailedSave->PendingClaims.Add(Journal.TransactionId, Journal);
							}
						}
						SavedSubsystem->Server_TryFinalizePendingRemovals();
					}
				});
				if (Callback) Callback(false, Journal.OriginalState.MineralType, 0);
				return;
			}
			CurrentState->PendingOutputCount = FMath::Max<int64>(0, CurrentState->PendingOutputCount - Journal.ClaimCount);
			const int64 TotalDurabilityCost = Journal.ClaimCount * static_cast<int64>(Journal.DurabilityCostPerItem);
			CurrentState->Durability = static_cast<int32>(FMath::Max<int64>(0, static_cast<int64>(CurrentState->Durability) - TotalDurabilityCost));
			TransactionSave->PendingClaims.Remove(Journal.TransactionId);
			if (UBuildingManagerSubsystem* Manager = TransactionSubsystem->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>())
			{
				Manager->SetBuildingItemValue(Journal.BuildingUniqueId, CurrentState->Durability);
			}
			if (WeakComponent.IsValid()) WeakComponent->Server_ApplyState(*CurrentState);
			TransactionSubsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), TransactionSave,
				[WeakThis, WeakComponent, Journal, Callback](const bool bStateSaved)
			{
				UMiningSubsystem* FinalSubsystem = WeakThis.Get();
				if (!FinalSubsystem) return;
				UInventorySubsystem* FinalInventory = FinalSubsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
				if (bStateSaved)
				{
					FinalSubsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
					FinalSubsystem->Server_TryFinalizePendingRemovals();
					if (FinalInventory)
					{
						FinalInventory->FinalizeInventoryTransaction(Journal.UserId, Journal.TransactionId);
					}
					if (Callback) Callback(true, Journal.OriginalState.MineralType, Journal.ClaimCount);
					return;
				}
				if (UMiningSaveGame* FailedSave = FinalSubsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
				{
					FailedSave->Buildings.Add(Journal.BuildingUniqueId, Journal.OriginalState);
					FailedSave->PendingClaims.Add(Journal.TransactionId, Journal);
				}
				if (UBuildingManagerSubsystem* Manager = FinalSubsystem->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>())
				{
					Manager->SetBuildingItemValue(Journal.BuildingUniqueId,
						Journal.OriginalState.Durability);
				}
				if (WeakComponent.IsValid()) WeakComponent->Server_ApplyState(Journal.OriginalState);
				if (FinalInventory)
				{
					FinalInventory->RollbackInventoryTransaction(Journal.UserId, Journal.TransactionId,
						Journal.InventorySlot, Journal.ResultItemId, Journal.ClaimCount,
						Journal.ResultItemValue,
						[WeakThis, Journal, Callback](const bool bRolledBack)
					{
						if (UMiningSubsystem* RollbackSubsystem = WeakThis.Get())
						{
							RollbackSubsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
							if (bRolledBack)
							{
								if (UMiningSaveGame* RollbackSave = RollbackSubsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
								{
									RollbackSave->PendingClaims.Remove(Journal.TransactionId);
									RollbackSubsystem->Server_SaveSaveGame(FUniqueNetIdRepl(),
										RollbackSave, [WeakThis, Journal](const bool bSaved)
									{
										if (UMiningSubsystem* SavedSubsystem = WeakThis.Get())
										{
											if (!bSaved)
											{
												if (UMiningSaveGame* FailedSave = SavedSubsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
												{
													FailedSave->PendingClaims.Add(Journal.TransactionId, Journal);
												}
											}
											SavedSubsystem->Server_TryFinalizePendingRemovals();
										}
									});
								}
							}
							if (!bRolledBack)
							{
								RollbackSubsystem->Server_TryFinalizePendingRemovals();
							}
						}
						if (Callback) Callback(false, Journal.OriginalState.MineralType, 0);
					});
					return;
				}
				FinalSubsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
				FinalSubsystem->Server_TryFinalizePendingRemovals();
				if (Callback) Callback(false, Journal.OriginalState.MineralType, 0);
			});
		});
	});
}

void UMiningSubsystem::RecoverPendingClaims(const FUniqueNetIdRepl& UserId)
{
	RecoverNextClaim(UserId);
}

void UMiningSubsystem::RecoverNextClaim(const FUniqueNetIdRepl& UserId)
{
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	UInventorySubsystem* Inventory = GetGameInstance() ? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!bWorldSaveReady || !SaveGame || !Inventory || !Inventory->IsInventoryLoaded(UserId))
	{
		return;
	}

	FMiningClaimJournal Journal;
	bool bHasPendingClaim = false;
	for (const TPair<FString, FMiningClaimJournal>& Pair : SaveGame->PendingClaims)
	{
		if (RobotPlayerIdentity::Matches(Pair.Value.UserId, UserId)
			&& !ActiveClaims.Contains(Pair.Value.BuildingUniqueId))
		{
			Journal = Pair.Value;
			bHasPendingClaim = true;
			break;
		}
	}
	if (!bHasPendingClaim)
	{
		return;
	}

	ActiveClaims.Add(Journal.BuildingUniqueId);
	const bool bInventoryCommitted = Inventory->HasAppliedInventoryTransaction(UserId, Journal.TransactionId);
	FMiningBuildingState PreviousState = Journal.OriginalState;
	if (const FMiningBuildingState* CurrentState = SaveGame->Buildings.Find(Journal.BuildingUniqueId))
	{
		PreviousState = *CurrentState;
	}
	FMiningBuildingState RecoveredState = Journal.OriginalState;
	if (bInventoryCommitted)
	{
		RecoveredState.PendingOutputCount = FMath::Max<int64>(0, RecoveredState.PendingOutputCount - Journal.ClaimCount);
		const int64 DurabilityCost = Journal.ClaimCount * static_cast<int64>(Journal.DurabilityCostPerItem);
		RecoveredState.Durability = static_cast<int32>(FMath::Max<int64>(0, static_cast<int64>(RecoveredState.Durability) - DurabilityCost));
	}
	SaveGame->Buildings.Add(Journal.BuildingUniqueId, RecoveredState);
	SaveGame->PendingClaims.Remove(Journal.TransactionId);
	if (UBuildingManagerSubsystem* Manager = GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>())
	{
		Manager->SetBuildingItemValue(Journal.BuildingUniqueId, RecoveredState.Durability);
	}
	if (const TWeakObjectPtr<UMiningBuildingComponent>* WeakComponent = RegisteredComponents.Find(Journal.BuildingUniqueId); WeakComponent && WeakComponent->IsValid())
	{
		WeakComponent->Get()->Server_ApplyState(RecoveredState);
	}

	const TWeakObjectPtr<UMiningSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, UserId, Journal, PreviousState, bInventoryCommitted](const bool bSaved)
	{
		UMiningSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		if (!bSaved)
		{
			if (UMiningSaveGame* FailedSave = Subsystem->GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl()))
			{
				FailedSave->Buildings.Add(Journal.BuildingUniqueId, PreviousState);
				FailedSave->PendingClaims.Add(Journal.TransactionId, Journal);
			}
			if (UBuildingManagerSubsystem* Manager = Subsystem->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>())
			{
				Manager->SetBuildingItemValue(Journal.BuildingUniqueId, PreviousState.Durability);
			}
			if (const TWeakObjectPtr<UMiningBuildingComponent>* WeakComponent = Subsystem->RegisteredComponents.Find(Journal.BuildingUniqueId); WeakComponent && WeakComponent->IsValid())
			{
				WeakComponent->Get()->Server_ApplyState(PreviousState);
			}
			Subsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
			Subsystem->Server_TryFinalizePendingRemovals();
			return;
		}

		Subsystem->ActiveClaims.Remove(Journal.BuildingUniqueId);
		Subsystem->Server_TryFinalizePendingRemovals();
		if (bInventoryCommitted)
		{
			if (UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
			{
				CurrentInventory->FinalizeInventoryTransaction(UserId, Journal.TransactionId);
			}
		}
		Subsystem->RecoverNextClaim(UserId);
	});
}

void UMiningSubsystem::Server_RemoveMiningState(const FString& BuildingUniqueId)
{
	UMiningSaveGame* SaveGame = GetSaveGame<UMiningSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame || BuildingUniqueId.IsEmpty())
	{
		return;
	}
	RegisteredComponents.Remove(BuildingUniqueId);
	if (!SaveGame->Buildings.Contains(BuildingUniqueId))
	{
		Server_TryFinalizePendingRemovals();
		return;
	}
	if (PreparingRemovalIds.Contains(BuildingUniqueId)
		|| SaveGame->PendingRemovalBuildingIds.Contains(BuildingUniqueId)) return;
	SaveGame->PendingRemovalBuildingIds.Add(BuildingUniqueId);
	PreparingRemovalIds.Add(BuildingUniqueId);
	PersistPendingRemovalMarker(BuildingUniqueId);
}

void UMiningSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (bLoadSucceeded)
	{
		Server_ReconcileRemovedBuildings();
		RecoverPendingClaims(UserId);
	}
}
