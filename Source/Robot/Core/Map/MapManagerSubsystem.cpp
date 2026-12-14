// Fill out your copyright notice in the Description page of Project Settings.


#include "MapManagerSubsystem.h"
#include "LoadingProcessTask.h"
#include "AsyncLoadingScreenLibrary.h"
#include "RobotMapDataAsset.h"
#include "Engine/AssetManager.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "TimerManager.h"
#include "WorldPartition/WorldPartitionSubsystem.h"

bool UMapManagerSubsystem::GetMapConfig(const FName& MapId, FMapConfig& MapConfig) const
{
	if (Map)
	{
		if (const auto Config = Map->FindRow<FMapConfig>(MapId, "MapConfigRow"))
		{
			MapConfig = *Config;
			return true;
		}
	}
	return false;
}

void UMapManagerSubsystem::LoadDataAssetAsync()
{
	FPrimaryAssetId AssetId(TEXT("RobotMapDataAsset"), FName("RobotMapDataAsset"));
	TArray<FPrimaryAssetId> AssetsToLoad;
	AssetsToLoad.Add(AssetId);

	// 开始异步加载，完成时回调
	UAssetManager::Get().LoadPrimaryAssets(AssetsToLoad, TArray<FName>(), FStreamableDelegate::CreateUObject(this, &UMapManagerSubsystem::OnDataAssetLoaded, AssetId));
}

void UMapManagerSubsystem::OnDataAssetLoaded(FPrimaryAssetId AssetId)
{
	bMapConfigLoadComplete = true;
	if (const URobotMapDataAsset* LoadedDataAsset = Cast<URobotMapDataAsset>(
		UAssetManager::Get().GetPrimaryAssetObject(AssetId)
	))
	{
		Map = LoadedDataAsset->MapDataTable;
	}
	bMapConfigLoadSucceeded = !Map.IsNull();
	if (!bMapConfigLoadSucceeded)
	{
		UE_LOG(LogTemp, Error, TEXT("地图配置数据资产加载失败，后续地图请求将被拒绝。AssetId=%s"), *AssetId.ToString());
	}
}

void UMapManagerSubsystem::CheckWorldCompleted(ULevelStreamingDynamic* Level, bool /*IsFirst*/, TFunction<void(bool bSuccess)> OnFinished)
{
	UWorld* World = GetWorld();
	if (!World || !OnFinished)
	{
		if (OnFinished)
		{
			OnFinished(false);
		}
		return;
	}
	CheckWorldCompletedInternal(Level, World->GetTimeSeconds() + MapLoadTimeoutSeconds, MoveTemp(OnFinished));
}

void UMapManagerSubsystem::CheckWorldCompletedInternal(TWeakObjectPtr<ULevelStreamingDynamic> Level, const double Deadline,
	TFunction<void(bool bSuccess)> OnFinished)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OnFinished(false);
		return;
	}
	if (!Level.IsValid())
	{
		OnFinished(false);
		return;
	}
	if (IsWorldComplete() && Level->GetLevelStreamingState() == ELevelStreamingState::LoadedVisible)
	{
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
		OnFinished(true);
		return;
	}
	if (World->GetTimeSeconds() >= Deadline)
	{
		UE_LOG(LogTemp, Error, TEXT("地图流送等待超时"));
		OnFinished(false);
		return;
	}

	FTimerHandle TimerHandle;
	TWeakObjectPtr<UMapManagerSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(TimerHandle,
		[WeakThis, Level, Deadline, OnFinished = MoveTemp(OnFinished)]() mutable
		{
			if (UMapManagerSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->CheckWorldCompletedInternal(Level, Deadline, MoveTemp(OnFinished));
			}
		}, 0.1f, false);
}

bool UMapManagerSubsystem::IsWorldComplete()
{
	UWorld* World = GetWorld();
	if (!World) return false;

	// UWorldPartitionSubsystem* WorldPartitionSubsystem = World->GetSubsystem<UWorldPartitionSubsystem>();
	// if (!WorldPartitionSubsystem) return false;
	// if (WorldPartitionSubsystem->IsAllStreamingCompleted())
	// {
	// 	// return true;
	//
	// 	if (const auto AreaManager = World->GetGameInstance()->GetSubsystem<UIslandAreaManager>())
	// 	{
	// 		if (AreaManager->IsAllAreaCompleted())
	// 		{
	// 			return true;
	// 		}
	// 	}
	// }
	UWorldPartitionSubsystem* WorldPartitionSubsystem = World->GetSubsystem<UWorldPartitionSubsystem>();
	if (!WorldPartitionSubsystem) return false;

	return WorldPartitionSubsystem->IsAllStreamingCompleted();
}

void UMapManagerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bMapConfigLoadComplete = false;
	bMapConfigLoadSucceeded = false;
	LoadDataAssetAsync();
}

void UMapManagerSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		for (TPair<FName, FTimerHandle>& Pair : FailedUnloadRetryTimers)
		{
			World->GetTimerManager().ClearTimer(Pair.Value);
		}
	}
	LoadedLevels.Empty();
	DungeonEntryPoints.Empty();
	UnloadingLevels.Empty();
	UnloadRequestAttempts.Empty();
	NextUnloadRequestTimes.Empty();
	FailedUnloadRetryTimers.Empty();
	LoadingTask = nullptr;
	Super::Deinitialize();
}

bool UMapManagerSubsystem::GetMapStartPoint(const FName& MapId, FVector& Location, FRotator& Rotation) const
{
	FMapConfig Config;
	if (GetMapConfig(MapId, Config))
	{
		Location = Config.PlayerStartLocation;
		Rotation = Config.PlayerStartRotation;
		return true;
	}
	return false;
}

void UMapManagerSubsystem::CheckLevelLoad(const FName& MapId, TFunction<void(bool bSuccess)> OnFinished)
{
	if (!OnFinished)
	{
		return;
	}
	if (!UnloadingLevels.Contains(MapId))
	{
		if (const auto Level = LoadedLevels.Find(MapId))
		{
			CheckWorldCompleted(*Level, true, MoveTemp(OnFinished));
			return;
		}
	}
	OnFinished(false);
}

void UMapManagerSubsystem::CheckLevelUnload(const FName& MapId, TFunction<void(bool bSuccess)> OnFinished)
{
	if (!OnFinished)
	{
		return;
	}
	if (LoadedLevels.Contains(MapId) && !UnloadingLevels.Contains(MapId) && !UnLoadMap(MapId))
	{
		OnFinished(false);
		return;
	}
	ULevelStreamingDynamic* const* Level = LoadedLevels.Find(MapId);
	UWorld* World = GetWorld();
	if (!World)
	{
		OnFinished(false);
		return;
	}
	if (!Level)
	{
		CleanupUnloadTracking(MapId, true);
		OnFinished(true);
		return;
	}
	if (!IsValid(*Level))
	{
		CleanupUnloadTracking(MapId, true);
		OnFinished(true);
		return;
	}
	if (!UnloadingLevels.Contains(MapId))
	{
		OnFinished(false);
		return;
	}
	CheckWorldUnloadedInternal(MapId, *Level, World->GetTimeSeconds() + MapLoadTimeoutSeconds, MoveTemp(OnFinished));
}

void UMapManagerSubsystem::CheckWorldUnloadedInternal(const FName MapId,
	const TWeakObjectPtr<ULevelStreamingDynamic> Level, const double Deadline,
	TFunction<void(bool bSuccess)> OnFinished)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		OnFinished(false);
		return;
	}
	if (!Level.IsValid() || !World->GetStreamingLevels().Contains(Level.Get()))
	{
		CleanupUnloadTracking(MapId, true);
		OnFinished(true);
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (UnloadRequestAttempts.FindRef(MapId) < FMath::Max(1, MaxUnloadRequestAttempts)
		&& Now >= NextUnloadRequestTimes.FindRef(MapId))
	{
		IssueUnloadRequest(MapId);
		if (!LoadedLevels.Contains(MapId))
		{
			OnFinished(true);
			return;
		}
	}
	if (Now >= Deadline)
	{
		// 最后重发一次请求并同步处理流送队列。不能直接从 World 数组删除仍处于 Loaded 状态的对象，
		// 否则可见关卡会失去流送管理且重新加载同一 MapId 时产生重复实例。
		if (Level.IsValid())
		{
			Level->bShouldBlockOnUnload = true;
		}
		IssueUnloadRequest(MapId);
		if (!LoadedLevels.Contains(MapId))
		{
			OnFinished(true);
			return;
		}
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
		const int32 Attempts = UnloadRequestAttempts.FindRef(MapId);
		bool bRemoved = !Level.IsValid() || !World->GetStreamingLevels().Contains(Level.Get());
		if (!bRemoved && Level.IsValid()
			&& (Level->GetLevelStreamingState() == ELevelStreamingState::Unloaded
				|| Level->GetLevelStreamingState() == ELevelStreamingState::Removed))
		{
			// 只有已经完成内存卸载的对象才允许从 World 流送列表移除，避免遗留可见 Actor。
			bRemoved = World->RemoveStreamingLevel(Level.Get());
		}
		if (!bRemoved)
		{
			if (Level.IsValid())
			{
				Level->bShouldBlockOnUnload = false;
			}
			// 同时保留 LoadedLevels 和 UnloadingLevels，阻止旧实例仍存在时重复加载同一 MapId。
			// 清空本轮计数；再次调用 UnLoadMap/CheckLevelUnload 时会开始新一轮有界重试。
			UnloadRequestAttempts.Remove(MapId);
			NextUnloadRequestTimes.Remove(MapId);
			UE_LOG(LogTemp, Error, TEXT("地图卸载重试和同步回收均失败：%s Attempts=%d"),
				*MapId.ToString(), Attempts);
			ScheduleFailedUnloadRetry(MapId);
		}
		else
		{
			CleanupUnloadTracking(MapId, true);
		}
		OnFinished(bRemoved);
		return;
	}
	FTimerHandle TimerHandle;
	const TWeakObjectPtr<UMapManagerSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(TimerHandle,
		[WeakThis, MapId, Level, Deadline, OnFinished = MoveTemp(OnFinished)]() mutable
		{
			if (UMapManagerSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->CheckWorldUnloadedInternal(MapId, Level, Deadline, MoveTemp(OnFinished));
			}
		}, 0.1f, false);
}

bool UMapManagerSubsystem::LoadMap(const FName& MapId)
{
	if (!IsMapConfigReady() || MapId.IsNone() || UnloadingLevels.Contains(MapId))
	{
		return false;
	}
	if (!LoadedLevels.Contains(MapId))
	{
		FMapConfig Config;
		if (GetMapConfig(MapId, Config))
		{
			bool bOutSuccess = false;
			FSoftObjectPath* Level = &Config.MapPath;
			ULevelStreamingDynamic* TargetDungeon = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(
				GetWorld(), TSoftObjectPtr<UWorld>(*Level), Config.MapLocation, FRotator::ZeroRotator, bOutSuccess, MapId.ToString()
			);
			if (bOutSuccess && TargetDungeon)
			{
				LoadedLevels.Add(MapId, TargetDungeon);
				UE_LOG(LogTemp, Log, TEXT("创建副本"));
				return true;
			}
			return false;
		}
		return false;
	}
	return true;
}

void UMapManagerSubsystem::RegisterDungeonEntryPoint(const FName MapId, USceneComponent* EntryPoint)
{
	if (!MapId.IsNone() && IsValid(EntryPoint))
	{
		DungeonEntryPoints.Add(MapId, EntryPoint);
	}
}

void UMapManagerSubsystem::UnregisterDungeonEntryPoint(const FName MapId, const USceneComponent* EntryPoint)
{
	if (const TWeakObjectPtr<USceneComponent>* Existing = DungeonEntryPoints.Find(MapId);
		Existing && Existing->Get() == EntryPoint)
	{
		DungeonEntryPoints.Remove(MapId);
	}
}

bool UMapManagerSubsystem::GetDungeonReconnectPoint(const FName MapId, FTransform& OutTransform) const
{
	OutTransform = FTransform::Identity;
	if (MapId.IsNone()) return false;
	if (const TWeakObjectPtr<USceneComponent>* EntryPoint = DungeonEntryPoints.Find(MapId))
	{
		if (const USceneComponent* Component = EntryPoint->Get())
		{
			OutTransform = Component->GetComponentTransform();
			return !OutTransform.ContainsNaN();
		}
	}
	FVector Location;
	FRotator Rotation;
	if (GetMapStartPoint(MapId, Location, Rotation))
	{
		OutTransform = FTransform(Rotation, Location);
		return true;
	}
	return false;
}
ULoadingProcessTask* UMapManagerSubsystem::ShowLoadingScreen(const FName& MapId)
{
	if (!IsRunningDedicatedServer())
	{
		UAsyncLoadingScreenLibrary::PlayLoadingScreen();
	}
	// if (LoadingTask)
	// {
	// 	return LoadingTask;
	// }
	// UAsyncLoadingScreenLibrary::PlayLoadingScreen();
	//
	// const auto Task = ULoadingProcessTask::CreateLoadingScreenProcessTask(Context, "Teleport");
	// if (LoadingPath.IsValid())
	// {
	// 	Task->SetLoadingImage(LoadingPath);
	// }
	// else
	// {
	// 	Task->SetLoadingImage(CurrentLoadingImage);
	// }
	// IsShowLoading = true;
	// LoadingTask = Task;
	//
	// //显示Loading界面时 切换FlexPartition的最大分帧创建限制
	// if (UIslandAreaStreamingSubsystem* IslandAreaStreamingSubsystem = GetGameInstance()->GetSubsystem<UIslandAreaStreamingSubsystem>())
	// {
	// 	IslandAreaStreamingSubsystem->ChangeSpawnLimit(true);
	// }
	//
	UE_LOG(LogTemp, Log, TEXT("显示Loading界面"));
	// return Task;
	return nullptr;
}

void UMapManagerSubsystem::HideLoadingScreen(ULoadingProcessTask* Task)
{
	if (!IsRunningDedicatedServer())
	{
		UAsyncLoadingScreenLibrary::StopLoadingScreen();
	}
	if (Task)
	{
		// if (!CurrentEnterIslandParam.KeepLoadingScreenOnCompleted)
		// {
		// 	if (Task == LoadingTask)
		// 	{
		// 		LoadingTask = nullptr;
		// 	}
		// 	UAsyncLoadingScreenLibrary::StopLoadingScreen();
		// 	if (Task->IsValidLowLevelFast())
		// 	{
		// 		Task->Unregister();
		// 	}
		// }
		// else
		// {
		// 	LoadingTask = Task;
		// }
		//
		// //关闭Loading界面时 切回FlexPartition的最大分帧创建限制
		// if (UIslandAreaStreamingSubsystem* IslandAreaStreamingSubsystem = GetGameInstance()->GetSubsystem<UIslandAreaStreamingSubsystem>())
		// {
		// 	IslandAreaStreamingSubsystem->ChangeSpawnLimit(false);
		// }
		//
		// IsShowLoading = false;
		UE_LOG(LogTemp, Log, TEXT("关闭Loading界面"));
	}
}

bool UMapManagerSubsystem::UnLoadMap(const FName& MapId)
{
	if (MapId.IsNone())
	{
		return false;
	}
	if (UnloadingLevels.Contains(MapId))
	{
		return IssueUnloadRequest(MapId);
	}
	if (!LoadedLevels.Contains(MapId))
	{
		return true; // 幂等：未追踪即视为已经卸载。
	}
	UnloadingLevels.Add(MapId);
	UnloadRequestAttempts.FindOrAdd(MapId) = 0;
	NextUnloadRequestTimes.FindOrAdd(MapId) = 0.0;
	if (IssueUnloadRequest(MapId))
	{
		return true;
	}
	CleanupUnloadTracking(MapId, false);
	return false;
}

bool UMapManagerSubsystem::RestoreMapAfterFailedUnload(const FName& MapId)
{
	UWorld* World = GetWorld();
	ULevelStreamingDynamic* const* FoundLevel = LoadedLevels.Find(MapId);
	if (!World || MapId.IsNone() || !FoundLevel || !IsValid(*FoundLevel)
		|| !World->GetStreamingLevels().Contains(*FoundLevel))
	{
		return false;
	}

	CleanupUnloadTracking(MapId, false);
	ULevelStreamingDynamic* Level = *FoundLevel;
	Level->bShouldBlockOnUnload = false;
	Level->SetIsRequestingUnloadAndRemoval(false);
	Level->SetShouldBeLoaded(true);
	Level->SetShouldBeVisible(true);
	return true;
}

void UMapManagerSubsystem::Server_TryUnloadMap(const FName& MapId, const APlayerController* IgnoredController)
{
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || MapId.IsNone())
	{
		return;
	}
	ULevelStreamingDynamic* const* LoadedLevel = LoadedLevels.Find(MapId);
	if (!LoadedLevel || !IsValid(*LoadedLevel))
	{
		return;
	}
	bool bMapStillInUse = false;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PlayerController = It->Get();
		if (PlayerController == IgnoredController) continue;
		if (const auto Controller = Cast<ARobotPlayerController>(PlayerController))
		{
			if (Controller->IsUsingDungeonMap(MapId))
			{
				bMapStillInUse = true;
				break;
			}
		}
	}
	if (!bMapStillInUse)
	{
		if (!UnLoadMap(MapId))
		{
			UE_LOG(LogTemp, Error, TEXT("无法发起服务器地图卸载：%s"), *MapId.ToString());
			return;
		}
		CheckLevelUnload(MapId, [MapId](const bool bSucceeded)
		{
			if (!bSucceeded)
			{
				UE_LOG(LogTemp, Error, TEXT("服务器地图卸载最终失败：%s"), *MapId.ToString());
			}
		});
	}
}

bool UMapManagerSubsystem::IssueUnloadRequest(const FName MapId)
{
	UWorld* World = GetWorld();
	ULevelStreamingDynamic* const* FoundLevel = LoadedLevels.Find(MapId);
	if (!FoundLevel || !IsValid(*FoundLevel))
	{
		CleanupUnloadTracking(MapId, true);
		return true;
	}
	if (!World)
	{
		return false;
	}
	int32& Attempts = UnloadRequestAttempts.FindOrAdd(MapId);
	if (Attempts >= FMath::Max(1, MaxUnloadRequestAttempts))
	{
		return false;
	}
	ULevelStreamingDynamic* Level = *FoundLevel;
	if (!World->GetStreamingLevels().Contains(Level))
	{
		CleanupUnloadTracking(MapId, true);
		return true;
	}
	Level->SetShouldBeVisible(false);
	Level->SetShouldBeLoaded(false);
	Level->SetIsRequestingUnloadAndRemoval(true);
	++Attempts;
	NextUnloadRequestTimes.FindOrAdd(MapId) = World->GetTimeSeconds()
		+ FMath::Max(0.1f, UnloadRetryIntervalSeconds);
	return true;
}

void UMapManagerSubsystem::CleanupUnloadTracking(const FName MapId, const bool bRemoveLoadedLevel)
{
	if (FTimerHandle* RetryTimer = FailedUnloadRetryTimers.Find(MapId))
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(*RetryTimer);
		}
		FailedUnloadRetryTimers.Remove(MapId);
	}
	if (bRemoveLoadedLevel)
	{
		LoadedLevels.Remove(MapId);
	}
	UnloadingLevels.Remove(MapId);
	UnloadRequestAttempts.Remove(MapId);
	NextUnloadRequestTimes.Remove(MapId);
}

void UMapManagerSubsystem::ScheduleFailedUnloadRetry(const FName MapId)
{
	UWorld* World = GetWorld();
	if (!World || MapId.IsNone() || FailedUnloadRetryTimers.Contains(MapId))
	{
		return;
	}
	FTimerHandle& RetryTimer = FailedUnloadRetryTimers.Add(MapId);
	const TWeakObjectPtr<UMapManagerSubsystem> WeakThis(this);
	World->GetTimerManager().SetTimer(RetryTimer, [WeakThis, MapId]()
	{
		if (UMapManagerSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->FailedUnloadRetryTimers.Remove(MapId);
			if (Subsystem->LoadedLevels.Contains(MapId) && Subsystem->UnloadingLevels.Contains(MapId))
			{
				if (Subsystem->GetWorld() && Subsystem->GetWorld()->GetNetMode() == NM_Client)
				{
					if (Subsystem->UnLoadMap(MapId))
					{
						Subsystem->CheckLevelUnload(MapId, [MapId](const bool bSucceeded)
						{
							if (!bSucceeded)
							{
								UE_LOG(LogTemp, Error, TEXT("客户端地图卸载恢复仍失败：%s"), *MapId.ToString());
							}
						});
					}
				}
				else
				{
					Subsystem->Server_TryUnloadMap(MapId);
				}
			}
		}
	}, FMath::Max(1.0f, FailedUnloadRetryDelaySeconds), false);
}

