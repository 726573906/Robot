// Fill out your copyright notice in the Description page of Project Settings.


#include "BuildingManagerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"

#include "BaseBuilding.h"
#include "Cfgs/BuildingDataAsset.h"
#include "Cfgs/WorldBuildingConfigDataAsset.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "Kismet/KismetMathLibrary.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Buildings/SaveGame/BuildingDataSaveGame.h"
#include "Robot/Modules/Crafting/CraftingSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/Data/ItemType.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"
#include "Robot/Modules/Task/BaseTaskComponent.h"
#include "Robot/Modules/Task/TaskTypes.h"
#include "Robot/Utility/AsyncLoad.h"
#include "Robot/Utility/CoreExtendUtil.h"
#include "TimerManager.h"
#include "UGCPartition/UGCPartitionSystem.h"
// DECLARE_CYCLE_STAT(TEXT("Process - OnSpawnFinished"), STAT_ProcessOnSpawnFinished, STATGROUP_FlexPartition);

namespace
{
	const FName BuildingSaveParticipant(TEXT("Buildings"));
	/** 建筑事务等待其他子系统收敛的最大重试次数，超时后释放活动锁并保留可恢复日志。 */
	constexpr int32 MaxBuildingTransactionRetries = 60;

	struct FConfiguredOrientedBox
	{
		FVector Center = FVector::ZeroVector;
		FVector Axes[3] = {FVector::ForwardVector, FVector::RightVector, FVector::UpVector};
		double Extents[3] = {0.0, 0.0, 0.0};
	};

bool MakeConfiguredOrientedBox(const FBox& LocalBounds, const FTransform& Transform, FConfiguredOrientedBox& OutBox)
	{
		if (!LocalBounds.IsValid || Transform.ContainsNaN())
		{
			return false;
		}
		const FVector LocalExtent = LocalBounds.GetExtent();
		const FVector Scale = Transform.GetScale3D().GetAbs();
		if (!FMath::IsFinite(LocalExtent.X) || !FMath::IsFinite(LocalExtent.Y) || !FMath::IsFinite(LocalExtent.Z)
			|| LocalExtent.X <= KINDA_SMALL_NUMBER || LocalExtent.Y <= KINDA_SMALL_NUMBER
			|| LocalExtent.Z <= KINDA_SMALL_NUMBER || !FMath::IsFinite(Scale.X)
			|| !FMath::IsFinite(Scale.Y) || !FMath::IsFinite(Scale.Z))
		{
			return false;
		}
		OutBox.Center = Transform.TransformPosition(LocalBounds.GetCenter());
		OutBox.Axes[0] = Transform.TransformVectorNoScale(FVector::ForwardVector).GetSafeNormal();
		OutBox.Axes[1] = Transform.TransformVectorNoScale(FVector::RightVector).GetSafeNormal();
		OutBox.Axes[2] = Transform.TransformVectorNoScale(FVector::UpVector).GetSafeNormal();
		OutBox.Extents[0] = LocalExtent.X * Scale.X;
		OutBox.Extents[1] = LocalExtent.Y * Scale.Y;
		OutBox.Extents[2] = LocalExtent.Z * Scale.Z;
		return !OutBox.Center.ContainsNaN() && !OutBox.Axes[0].IsNearlyZero()
			&& !OutBox.Axes[1].IsNearlyZero() && !OutBox.Axes[2].IsNearlyZero();
	}

bool HasSeparatingAxis(const FConfiguredOrientedBox& A, const FConfiguredOrientedBox& B, const FVector& CandidateAxis)
	{
		const double AxisSizeSquared = CandidateAxis.SizeSquared();
		if (AxisSizeSquared <= UE_DOUBLE_SMALL_NUMBER)
		{
			return false;
		}
		const FVector Axis = CandidateAxis / FMath::Sqrt(AxisSizeSquared);
		double RadiusA = 0.0;
		double RadiusB = 0.0;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			RadiusA += A.Extents[Index] * FMath::Abs(FVector::DotProduct(A.Axes[Index], Axis));
			RadiusB += B.Extents[Index] * FMath::Abs(FVector::DotProduct(B.Axes[Index], Axis));
		}
		const double CenterDistance = FMath::Abs(FVector::DotProduct(B.Center - A.Center, Axis));
		// 边界接触不算体积重叠，避免相邻建筑因浮点误差被拒绝。
		return CenterDistance + KINDA_SMALL_NUMBER >= RadiusA + RadiusB;
	}

bool DoConfiguredBoundsOverlap(const FBox& BoundsA, const FTransform& TransformA, const FBox& BoundsB, const FTransform& TransformB)
	{
		FConfiguredOrientedBox A;
		FConfiguredOrientedBox B;
		if (!MakeConfiguredOrientedBox(BoundsA, TransformA, A)
			|| !MakeConfiguredOrientedBox(BoundsB, TransformB, B))
		{
			// 无效占用配置不能绕过客户端放置预检；配置启动校验也会禁用该建筑配置。
			return true;
		}
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (HasSeparatingAxis(A, B, A.Axes[Index]) || HasSeparatingAxis(A, B, B.Axes[Index]))
			{
				return false;
			}
		}
		for (int32 AIndex = 0; AIndex < 3; ++AIndex)
		{
			for (int32 BIndex = 0; BIndex < 3; ++BIndex)
			{
				if (HasSeparatingAxis(A, B, FVector::CrossProduct(A.Axes[AIndex], B.Axes[BIndex])))
				{
					return false;
				}
			}
		}
		return true;
	}
}

FString UBuildingManagerSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid())
	{
		return Super::GetSaveOwnerKey(UserId);
	}
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (const UWorldContextSubsystem* SessionSubsystem = GameInstance->GetSubsystem<UWorldContextSubsystem>())
		{
			const FString WorldNamespace = SessionSubsystem->GetWorldSaveNamespace();
			return WorldNamespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *WorldNamespace);
		}
	}
	return FString();
}

ERobotSaveScope UBuildingManagerSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

void UBuildingManagerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	ServerCreatedUnixTime = FDateTime::UtcNow().ToUnixTimestamp();
	ServerCreatedMonotonicTime = FPlatformTime::Seconds();
	Super::Initialize(Collection);
	BindServer(Collection);
	LoadDataAssetAsync();
}

void UBuildingManagerSubsystem::Deinitialize()
{
	// 解绑动态委托，避免 GameInstance 子系统重建或 PIE 重开后回调已销毁对象。
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UServerSubsystem* Server = GameInstance->GetSubsystem<UServerSubsystem>())
		{
			Server->OnServerStartGame.RemoveAll(this);
			Server->OnServerQuitGame.RemoveAll(this);
			Server->OnServerAutoSave.RemoveAll(this);
		}
	}
	OnBuildingCompleted.Clear();
	OnBuildingActorReady.Clear();

	// 只清理运行态索引和等待集合；Actor 销毁交由世界/分区系统按生命周期处理。
	BuildingMap.Empty();
	BuildingItemIndex.Empty();
	BuildingRootIdIndex.Empty();
	ItemIdMap.Empty();
	PendingBuildingLoadUsers.Empty();
	PendingTransactionRecoveryUsers.Empty();
	ActiveBuildingTransactions.Empty();
	BuildingTransactionRetryCounts.Empty();
	ActiveBuildingDestructions.Empty();
	ActiveBuildingRepairTransactions.Empty();
	DestructionIdsInRecovery.Empty();
	PendingDestructionJournalWrites.Empty();
	PendingDestructionRecoveryCallbacks.Empty();
	bDestructionRecoveryInFlight = false;
	bBuildingsInitialized = false;
	bWorldBuildingConfigLoaded = false;
	bSystemBuildingsInitialized = false;
	bRestoringBuildings = false;
	bAutoSaveInFlight = false;
	ActiveClientPreviewBuilding.Reset();
	Super::Deinitialize();
}

void UBuildingManagerSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(BuildingSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UBuildingManagerSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UBuildingManagerSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerAutoSave.AddDynamic(this, &UBuildingManagerSubsystem::OnServerAutoSave);
}

FString UBuildingManagerSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_Building);
}

TSubclassOf<UBaseSaveGame> UBuildingManagerSubsystem::GetSaveGameClass()
{
	return UBuildingDataSaveGame::StaticClass();
}

bool UBuildingManagerSubsystem::CanParticipateInUnifiedAutoSave(const FUniqueNetIdRepl& UserId) const
{
	return !UserId.IsValid() && bBuildingsInitialized && bWorldDirty
		&& ActiveBuildingTransactions.IsEmpty()
		&& ActiveBuildingDestructions.IsEmpty()
		&& ActiveBuildingRepairTransactions.IsEmpty();
}

bool UBuildingManagerSubsystem::PrepareDataForUnifiedSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldDirty) return true;
	if (!CanParticipateInUnifiedAutoSave(UserId)) return false;
	PrepareBuildingsForAutoSave();
	return AutoSavePreparedWorldRevision == WorldDataRevision;
}

void UBuildingManagerSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	if (bBuildingsInitialized)
	{
		return;
	}
	if (const UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
	{
		if (SaveGame->ServerCreatedUnixTime > 0)
		{
			ServerCreatedUnixTime = SaveGame->ServerCreatedUnixTime;
			AccumulatedServerRunSeconds = FMath::Max<int64>(0, SaveGame->AccumulatedServerRunSeconds);
			ServerCreatedMonotonicTime = FPlatformTime::Seconds();
		}
		else
		{
			// 全新世界使用 Initialize 时记录的服务器创建 UTC，并从零累计在线运行时间。
			AccumulatedServerRunSeconds = 0;
			MarkWorldDirty();
		}
		TArray<FBuildingDatas> BuildingsToRestore;
		for (const FBuildingDatas& SavedGroup : SaveGame->Buildings)
		{
			if (SaveGame->PendingDestroyedBuildingIds.Contains(SavedGroup.Building.UniqueId))
			{
				continue;
			}
			FBuildingDatas FilteredGroup = SavedGroup;
			TSet<FString> RemovedIds = SaveGame->PendingDestroyedBuildingIds;
			bool bAddedDescendant = true;
			while (bAddedDescendant)
			{
				bAddedDescendant = false;
				for (const FBuildingData& Child : FilteredGroup.Children)
				{
					if (!RemovedIds.Contains(Child.UniqueId) && RemovedIds.Contains(Child.ParentUniqueId))
					{
						RemovedIds.Add(Child.UniqueId);
						bAddedDescendant = true;
					}
				}
			}
			FilteredGroup.Children.RemoveAll([&RemovedIds](const FBuildingData& Child)
			{
				return RemovedIds.Contains(Child.UniqueId);
			});
			BuildingsToRestore.Add(MoveTemp(FilteredGroup));
		}
		bBuildingsInitialized = InitBuildings(BuildingsToRestore);
		if (!bBuildingsInitialized)
		{
			UE_LOG(LogTemp, Error, TEXT("建筑存档未能完整恢复，本次加载已回滚，原存档不会被覆盖。"));
		}
		else
		{
			if (bWorldBuildingConfigLoaded) InitializeSystemBuildings();
			// PendingTransactions 可能属于尚未登录的其他玩家。其创建事务已经在世界日志中
			// 预留 UniqueId，启动时必须一并推进序号，避免当前玩家的新建筑复用该 ID。
			for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
			{
				const FString& ReservedUniqueId = Pair.Value.BuildingData.UniqueId;
				if (ReservedUniqueId.IsNumeric())
				{
					const int64 NumericId = FCString::Atoi64(*ReservedUniqueId);
					if (NumericId >= 0 && NumericId < MAX_int64)
					{
						NextUniqueId = FMath::Max(NextUniqueId, NumericId + 1);
					}
				}
			}
		}
	}
}

void UBuildingManagerSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldSaveId;
	Server_LoadSaveGame(WorldSaveId, [this, UserId, WorldSaveId](const bool bWasSuccessful,
		const bool bSaveNotFound, UBaseSaveGame* InSaveGame)
	{
		if (!bWasSuccessful || !Cast<UBuildingDataSaveGame>(InSaveGame))
		{
			EnsureSaveGameAfterLoad(WorldSaveId, bWasSuccessful, bSaveNotFound);
			CompleteBuildingLoad(UserId, false);
			return;
		}
		if (!BuildingDataTable || !ItemDataTable)
		{
			PendingBuildingLoadUsers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
			return;
		}
		Init(WorldSaveId);
		if (!GetSaveGame<UBuildingDataSaveGame>(WorldSaveId) || !bBuildingsInitialized)
		{
			CompleteBuildingLoad(UserId, false);
			return;
		}
		RecoverPendingDestructions([this, UserId](const bool bDestructionsRecovered)
		{
			if (!bDestructionsRecovered)
			{
				CompleteBuildingLoad(UserId, false);
				return;
			}
			RecoverPendingTransactions(UserId, [this, UserId](const bool bTransactionsRecovered)
			{
				if (!bTransactionsRecovered)
				{
					CompleteBuildingLoad(UserId, false);
					return;
				}
				RecoverPendingRepairTransactions(UserId, [this, UserId](const bool bRepairRecovered)
				{
					CompleteBuildingLoad(UserId, bRepairRecovered);
				});
			});
		});
	});
}

void UBuildingManagerSubsystem::CompleteBuildingLoad(const FUniqueNetIdRepl& UserId, const bool bSucceeded)
{
	if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		ServerSubsystem->CompletePlayerLoad(UserId, BuildingSaveParticipant, bSucceeded);
	}
}

void UBuildingManagerSubsystem::RecoverPendingDestructions(const FRobotWriteSaveCallback& Callback)
{
	PendingDestructionRecoveryCallbacks.Add(Callback);
	if (bDestructionRecoveryInFlight || !PendingDestructionJournalWrites.IsEmpty())
	{
		return;
	}
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame || SaveGame->PendingDestroyedBuildingIds.IsEmpty())
	{
		CompletePendingDestructionRecovery(SaveGame != nullptr);
		return;
	}

	bDestructionRecoveryInFlight = true;
	const TSet<FString> RecoveringIds = SaveGame->PendingDestroyedBuildingIds;
	DestructionIdsInRecovery = RecoveringIds;
	ActiveBuildingDestructions.Append(RecoveringIds);
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, RecoveringIds](const bool bFilteredWorldSaved)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager || !bFilteredWorldSaved)
		{
			if (Manager)
			{
				Manager->CompletePendingDestructionRecovery(false);
			}
			return;
		}
		if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
		{
			for (const FString& RecoveringId : RecoveringIds)
			{
				CurrentSave->PendingDestroyedBuildingIds.Remove(RecoveringId);
			}
		}
		Manager->SaveBuildingsWithRetry([WeakThis, RecoveringIds](const bool bTombstonesCleared)
		{
			if (UBuildingManagerSubsystem* InnerManager = WeakThis.Get())
			{
				if (!bTombstonesCleared)
				{
					if (UBuildingDataSaveGame* CurrentSave = InnerManager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
					{
						CurrentSave->PendingDestroyedBuildingIds.Append(RecoveringIds);
					}
				}
				InnerManager->CompletePendingDestructionRecovery(bTombstonesCleared);
			}
		});
	});
}

void UBuildingManagerSubsystem::CompletePendingDestructionRecovery(const bool bSucceeded)
{
	bDestructionRecoveryInFlight = false;
	if (bSucceeded)
	{
		for (const FString& RecoveredId : DestructionIdsInRecovery)
		{
			ActiveBuildingDestructions.Remove(RecoveredId);
		}
	}
	DestructionIdsInRecovery.Empty();
	if (bSucceeded)
	{
		if (const UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()); SaveGame && !SaveGame->PendingDestroyedBuildingIds.IsEmpty() && PendingDestructionJournalWrites.IsEmpty())
		{
			RecoverPendingDestructions(FRobotWriteSaveCallback());
			return;
		}
	}
	TArray<FRobotWriteSaveCallback> Callbacks = MoveTemp(PendingDestructionRecoveryCallbacks);
	PendingDestructionRecoveryCallbacks.Reset();
	for (const FRobotWriteSaveCallback& PendingCallback : Callbacks)
	{
		if (PendingCallback)
		{
			PendingCallback(bSucceeded);
		}
	}
}

void UBuildingManagerSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	if (!ActiveBuildingDestructions.IsEmpty())
	{
		RecoverPendingDestructions([this, UserId](const bool bSucceeded)
		{
			if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			{
				ServerSubsystem->CompletePlayerSave(UserId, BuildingSaveParticipant, bSucceeded);
			}
		});
		return;
	}
	if (!bWorldDirty && ActiveBuildingTransactions.IsEmpty() && ActiveBuildingDestructions.IsEmpty()
		&& ActiveBuildingRepairTransactions.IsEmpty())
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, BuildingSaveParticipant, true);
		}
		return;
	}
	SaveBuildingsWithRetry([this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, BuildingSaveParticipant, bSucceeded);
		}
	});
}

void UBuildingManagerSubsystem::SaveBuildings(const FRobotWriteSaveCallback& Callback)
{
	const FUniqueNetIdRepl WorldSaveId;
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	SaveGame->Buildings = GetBuildings();
	SaveGame->ServerCreatedUnixTime = ServerCreatedUnixTime;
	const double CurrentRunSeconds = ServerCreatedMonotonicTime > 0.0 ? FMath::Max(0.0, FPlatformTime::Seconds() - ServerCreatedMonotonicTime) : 0.0;
	SaveGame->AccumulatedServerRunSeconds = AccumulatedServerRunSeconds
		+ FMath::FloorToInt64(CurrentRunSeconds);
	const uint64 SavedWorldRevision = WorldDataRevision;
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, SavedWorldRevision, Callback](const bool bSucceeded)
	{
		if (UBuildingManagerSubsystem* Manager = WeakThis.Get(); Manager && bSucceeded && Manager->WorldDataRevision == SavedWorldRevision)
		{
			Manager->bWorldDirty = false;
		}
		if (UBuildingManagerSubsystem* Manager = WeakThis.Get(); Manager && bSucceeded && Manager->GetWorld())
		{
			Manager->LastAutoSaveTime = Manager->GetWorld()->GetTimeSeconds();
		}
		if (Callback)
		{
			Callback(bSucceeded);
		}
	});
}

void UBuildingManagerSubsystem::SaveBuildingsWithRetry(const FRobotWriteSaveCallback& Callback, const int32 RemainingRetries)
{
	const int32 Retries = RemainingRetries < 0 ? TransactionSaveRetryCount : RemainingRetries;
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildings([WeakThis, Callback, Retries](const bool bSucceeded)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (bSucceeded || !Manager || Retries <= 0)
		{
			if (Callback)
			{
				Callback(bSucceeded);
			}
			return;
		}

		UWorld* World = Manager->GetWorld();
		if (!World)
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		UE_LOG(LogTemp, Warning, TEXT("建筑事务世界存档写入失败，将重试。RemainingRetries=%d"), Retries);
		FTimerHandle RetryHandle;
		World->GetTimerManager().SetTimer(RetryHandle, FTimerDelegate::CreateLambda(
			[WeakThis, Callback, Retries]()
			{
				if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
				{
					RetryManager->SaveBuildingsWithRetry(Callback, Retries - 1);
				}
				else if (Callback)
				{
					Callback(false);
				}
			}), FMath::Max(0.01f, Manager->TransactionSaveRetryDelaySeconds), false);
	});
}

bool UBuildingManagerSubsystem::ScheduleBuildingTransactionRetry(const FString& TransactionId,
	const FRobotWriteSaveCallback& FailureCallback, TFunction<void()> RetryOperation)
{
	UWorld* World = GetWorld();
	if (!World || !RetryOperation || TransactionId.IsEmpty())
	{
		if (FailureCallback) FailureCallback(false);
		return false;
	}
	int32& RetryCount = BuildingTransactionRetryCounts.FindOrAdd(TransactionId);
	if (RetryCount >= MaxBuildingTransactionRetries)
	{
		UE_LOG(LogTemp, Error,
			TEXT("建筑事务等待外部子系统收敛超时，释放活动锁并保留日志等待登录恢复。TransactionId=%s"),
			*TransactionId);
		BuildingTransactionRetryCounts.Remove(TransactionId);
		ActiveBuildingTransactions.Remove(TransactionId);
		if (FailureCallback) FailureCallback(false);
		return false;
	}
	++RetryCount;
	FTimerHandle RetryHandle;
	World->GetTimerManager().SetTimer(RetryHandle, FTimerDelegate::CreateLambda(MoveTemp(RetryOperation)),
		FMath::Max(0.1f, TransactionRecoveryRetryIntervalSeconds), false);
	return true;
}

void UBuildingManagerSubsystem::PersistBuildingTransactionPhase(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const bool bFinishAfterSave, const FRobotWriteSaveCallback& Callback)
{
	const UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame || !SaveGame->PendingTransactions.Contains(TransactionId))
	{
		ActiveBuildingTransactions.Remove(TransactionId);
		if (Callback)
		{
			Callback(false);
		}
		return;
	}

	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, UserId, TransactionId, bFinishAfterSave, Callback](const bool bSaved)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager)
		{
			return;
		}
		if (bSaved)
		{
			if (bFinishAfterSave)
			{
				Manager->FinishBuildingTransaction(UserId, TransactionId, Callback);
			}
			else
			{
				Manager->ProcessBuildingTransaction(UserId, TransactionId, Callback);
			}
			return;
		}
		UE_LOG(LogTemp, Error,
			TEXT("建筑事务阶段存档持续失败，保持事务锁并等待后台恢复。TransactionId=%s"), *TransactionId);
		Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, UserId, TransactionId, bFinishAfterSave, Callback]()
		{
			if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
			{
				RetryManager->PersistBuildingTransactionPhase(UserId, TransactionId, bFinishAfterSave, Callback);
			}
		});
	});
}

void UBuildingManagerSubsystem::PersistAbortedBuildingTransaction(const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, TransactionId, Callback](const bool bSaved)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager)
		{
			return;
		}
		if (bSaved)
		{
			Manager->ActiveBuildingTransactions.Remove(TransactionId);
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		UE_LOG(LogTemp, Error,
			TEXT("建筑事务已回滚但日志清理尚未落盘，保持事务锁并等待后台恢复。TransactionId=%s"), *TransactionId);
		Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, TransactionId, Callback]()
		{
			if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
			{
				RetryManager->PersistAbortedBuildingTransaction(TransactionId, Callback);
			}
		});
	});
}

void UBuildingManagerSubsystem::PersistCompletedBuildingTransaction(const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, TransactionId, Callback](const bool bSaved)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager)
		{
			return;
		}
		if (bSaved)
		{
			Manager->ActiveBuildingTransactions.Remove(TransactionId);
			if (Callback)
			{
				Callback(true);
			}
			return;
		}
		UE_LOG(LogTemp, Error,
			TEXT("建筑事务已提交但日志清理尚未落盘，保持事务锁并等待后台恢复。TransactionId=%s"), *TransactionId);
		Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, TransactionId, Callback]()
		{
			if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
			{
				RetryManager->PersistCompletedBuildingTransaction(TransactionId, Callback);
			}
		});
	});
}

void UBuildingManagerSubsystem::CreateBuildingTransactional(const FUniqueNetIdRepl& UserId, const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId, const int32 InventorySlot, const int32 ItemValue, const FRobotWriteSaveCallback& Callback)
{
	const FUniqueNetIdRepl WorldSaveId;
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(WorldSaveId);
	FBuildingConfig BuildingConfig;
	if (!UserId.IsValid() || !SaveGame || ItemId.IsEmpty() || InventorySlot < 0
		|| !GetBuildingConfig(ItemId, BuildingConfig)
		|| !CheckCreateBuilding(ItemId, Transform, ParentUniqueId,
			GetGameInstance()->GetSubsystem<UServerSubsystem>()->GetPlayerAccountId(UserId),
			RobotPlayerIdentity::MakeKey(UserId)))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (!ParentUniqueId.IsEmpty())
	{
		const UBuildingItem* ParentItem = FindBuildingItem(ParentUniqueId);
		const FBuildingConfig ParentConfig = ParentItem ? ParentItem->GetBuildingConfig() : FBuildingConfig();
		int32 ReservedChildCount = ParentItem ? ParentItem->GetChildCount() : 0;
		for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
		{
			const FBuildingTransactionJournal& Pending = Pair.Value;
			if (Pending.Operation == EBuildingTransactionOperation::Create
				&& Pending.BuildingData.ParentUniqueId == ParentUniqueId
				&& !FindBuildingItem(Pending.BuildingData.UniqueId))
			{
				++ReservedChildCount;
			}
		}
		if (!ParentItem || (ParentConfig.MaxChildren >= 0 && ReservedChildCount >= ParentConfig.MaxChildren))
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
	}
	for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		const FBuildingTransactionJournal& Pending = Pair.Value;
		if (Pending.Operation == EBuildingTransactionOperation::Remove
			&& !ParentUniqueId.IsEmpty() && Pending.BuildingData.UniqueId == ParentUniqueId)
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		if (Pending.Operation == EBuildingTransactionOperation::Create
			&& RobotPlayerIdentity::MatchesStoredKey(Pending.UserId, UserId) && Pending.BuildingData.ItemId == ItemId
			&& Pending.BuildingData.ParentUniqueId == ParentUniqueId
			&& Pending.BuildingData.Transform.Equals(Transform))
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
	}

	FBuildingTransactionJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.UserId = RobotPlayerIdentity::MakeKey(UserId);
	Journal.BuildingData.UniqueId = GeneratedUniqueId();
	Journal.BuildingData.ParentUniqueId = ParentUniqueId;
	Journal.BuildingData.ItemId = ItemId;
	Journal.BuildingData.OwnerUserId = GetGameInstance()->GetSubsystem<UServerSubsystem>()->GetPlayerAccountId(UserId);
	if (Journal.BuildingData.OwnerUserId.IsEmpty())
	{
		Journal.BuildingData.OwnerUserId = Journal.UserId;
	}
	Journal.BuildingData.Transform = Transform;
	Journal.BuildingData.BuildStartTime = GetNow();
	Journal.BuildingData.BuildTime = FMath::Max<int64>(0, BuildingConfig.Time);
	Journal.BuildingData.State = Journal.BuildingData.BuildTime == 0
		? EBuildingState::Complete : EBuildingState::Building;
	Journal.BuildingData.MaxHealth = FMath::Max(1.0f, BuildingConfig.MaxHealth);
	Journal.BuildingData.CurrentHealth = Journal.BuildingData.MaxHealth;
	Journal.BuildingData.ItemValue = ItemValue;
	Journal.InventorySlot = InventorySlot;
	Journal.ItemDelta = -1;
	Journal.ItemValue = ItemValue;
	Journal.Operation = EBuildingTransactionOperation::Create;
	Journal.Phase = EBuildingTransactionPhase::Prepared;
	SaveGame->PendingTransactions.Add(Journal.TransactionId, Journal);
	ActiveBuildingTransactions.Add(Journal.TransactionId);
	BuildingTransactionRetryCounts.Remove(Journal.TransactionId);

	const FString TransactionId = Journal.TransactionId;
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, UserId, TransactionId, Callback](const bool bPrepared)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager)
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		if (!bPrepared)
		{
			Manager->ActiveBuildingTransactions.Remove(TransactionId);
			if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->PendingTransactions.Remove(TransactionId);
			}
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		Manager->ProcessBuildingTransaction(UserId, TransactionId, Callback);
	});
}

void UBuildingManagerSubsystem::RemoveBuildingTransactional(const FUniqueNetIdRepl& UserId, const FString& UniqueId, const int32 InventorySlot, const FRobotWriteSaveCallback& Callback)
{
	const FUniqueNetIdRepl WorldSaveId;
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(WorldSaveId);
	FBuildingData BuildingData;
	int32 ItemValue = 0;
	if (!UserId.IsValid() || !SaveGame || InventorySlot < 0
		|| !CheckRemoveBuilding(UniqueId, RobotPlayerIdentity::MakeKey(UserId), UserId.ToString())
		|| !GetBuildingDataByUniqueId(UniqueId, BuildingData, ItemValue))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		const FBuildingTransactionJournal& Pending = Pair.Value;
		if ((Pending.Operation == EBuildingTransactionOperation::Remove
				&& Pending.BuildingData.UniqueId == UniqueId)
			|| (Pending.Operation == EBuildingTransactionOperation::Create
				&& Pending.BuildingData.ParentUniqueId == UniqueId))
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
	}

	FBuildingTransactionJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.UserId = RobotPlayerIdentity::MakeKey(UserId);
	Journal.BuildingData = BuildingData;
	Journal.InventorySlot = InventorySlot;
	Journal.ItemDelta = 1;
	Journal.ItemValue = ItemValue;
	Journal.Operation = EBuildingTransactionOperation::Remove;
	Journal.Phase = EBuildingTransactionPhase::Prepared;
	SaveGame->PendingTransactions.Add(Journal.TransactionId, Journal);
	ActiveBuildingTransactions.Add(Journal.TransactionId);
	BuildingTransactionRetryCounts.Remove(Journal.TransactionId);

	const FString TransactionId = Journal.TransactionId;
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, UserId, TransactionId, Callback](const bool bPrepared)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager)
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		if (!bPrepared)
		{
			Manager->ActiveBuildingTransactions.Remove(TransactionId);
			if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->PendingTransactions.Remove(TransactionId);
			}
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		Manager->ProcessBuildingTransaction(UserId, TransactionId, Callback);
	});
}

void UBuildingManagerSubsystem::RecoverPendingTransactions(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback)
{
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!InventorySubsystem || !InventorySubsystem->IsInventoryLoaded(UserId))
	{
		PendingTransactionRecoveryUsers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
		return;
	}
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}

	FString NextTransactionId;
	for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		if (RobotPlayerIdentity::MatchesStoredKey(Pair.Value.UserId, UserId)
			&& !ActiveBuildingTransactions.Contains(Pair.Key))
		{
			NextTransactionId = Pair.Key;
			break;
		}
	}
	if (NextTransactionId.IsEmpty())
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}

	ActiveBuildingTransactions.Add(NextTransactionId);
	BuildingTransactionRetryCounts.Remove(NextTransactionId);
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	ProcessBuildingTransaction(UserId, NextTransactionId,
		[WeakThis, UserId, NextTransactionId, Callback](const bool bSucceeded)
	{
		if (UBuildingManagerSubsystem* Manager = WeakThis.Get())
		{
			const UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
			// 已取消的创建事务在成功回滚后，主动请求仍应收到失败；但登录恢复只关心
			// 日志是否已经安全清理，不能因此把整个玩家加载判定为失败。
			const bool bTransactionCleaned = CurrentSave && !CurrentSave->PendingTransactions.Contains(NextTransactionId);
			if (bSucceeded || bTransactionCleaned)
			{
				Manager->RecoverPendingTransactions(UserId, Callback);
			}
			else if (Callback)
			{
				Callback(false);
			}
		}
		else if (Callback)
		{
			Callback(false);
		}
	});
}

void UBuildingManagerSubsystem::RecoverPendingRepairTransactions(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	UInventorySubsystem* InventorySubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!SaveGame || !InventorySubsystem || !InventorySubsystem->IsInventoryLoaded(UserId))
	{
		if (Callback) Callback(false);
		return;
	}

	FString NextTransactionId;
	for (const TPair<FString, FBuildingRepairTransactionJournal>& Pair : SaveGame->PendingRepairTransactions)
	{
		if (RobotPlayerIdentity::MatchesStoredKey(Pair.Value.UserId, UserId)
			&& !ActiveBuildingRepairTransactions.Contains(Pair.Value.BuildingUniqueId))
		{
			NextTransactionId = Pair.Key;
			break;
		}
	}
	if (NextTransactionId.IsEmpty())
	{
		if (Callback) Callback(true);
		return;
	}

	const FBuildingRepairTransactionJournal* Journal = SaveGame->PendingRepairTransactions.Find(NextTransactionId);
	if (!Journal)
	{
		if (Callback) Callback(false);
		return;
	}
	const FString BuildingUniqueId = Journal->BuildingUniqueId;
	ActiveBuildingRepairTransactions.Add(BuildingUniqueId);
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	const FRobotWriteSaveCallback Continue = [WeakThis, UserId, Callback](const bool bSucceeded)
	{
		if (UBuildingManagerSubsystem* Manager = WeakThis.Get())
		{
			if (bSucceeded)
			{
				Manager->RecoverPendingRepairTransactions(UserId, Callback);
			}
			else if (Callback)
			{
				Callback(false);
			}
		}
		else if (Callback)
		{
			Callback(bSucceeded);
		}
	};
	if (Journal->Phase == EBuildingRepairTransactionPhase::WorldCommitted)
	{
		FinishBuildingRepairTransaction(UserId, NextTransactionId, Continue);
	}
	else
	{
		AbortBuildingRepairTransaction(UserId, NextTransactionId, Continue);
	}
}

void UBuildingManagerSubsystem::FinishBuildingRepairTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	UInventorySubsystem* InventorySubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	FBuildingRepairTransactionJournal* Journal = SaveGame
		? SaveGame->PendingRepairTransactions.Find(TransactionId) : nullptr;
	if (!SaveGame || !InventorySubsystem || !Journal)
	{
		ActiveBuildingRepairTransactions.Remove(Journal ? Journal->BuildingUniqueId : FString());
		if (Callback) Callback(false);
		return;
	}

	const FString BuildingUniqueId = Journal->BuildingUniqueId;
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	InventorySubsystem->FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, TransactionId, BuildingUniqueId, Callback](const bool bFinalized)
		{
			UBuildingManagerSubsystem* Manager = WeakThis.Get();
			if (!Manager)
			{
				if (Callback) Callback(false);
				return;
			}
			if (!bFinalized)
			{
				Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, UserId, TransactionId, Callback]()
				{
					if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
					{
						RetryManager->FinishBuildingRepairTransaction(UserId, TransactionId, Callback);
					}
				});
				return;
			}
			if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->PendingRepairTransactions.Remove(TransactionId);
			}
			Manager->SaveBuildingsWithRetry([WeakThis, BuildingUniqueId, Callback](const bool bSaved)
			{
				if (UBuildingManagerSubsystem* CurrentManager = WeakThis.Get())
				{
					CurrentManager->ActiveBuildingRepairTransactions.Remove(BuildingUniqueId);
					// WorldCommitted + inventory 已经完成后，清理日志是幂等的；写盘失败时
					// 保留日志，下一次加载会再次进入 Finish 流程。
					if (Callback) Callback(bSaved || CurrentManager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()) != nullptr);
				}
				else if (Callback)
				{
					Callback(false);
				}
			});
		});
}

void UBuildingManagerSubsystem::AbortBuildingRepairTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	UInventorySubsystem* InventorySubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	FBuildingRepairTransactionJournal* Journal = SaveGame
		? SaveGame->PendingRepairTransactions.Find(TransactionId) : nullptr;
	if (!SaveGame || !InventorySubsystem || !Journal)
	{
		if (Callback) Callback(false);
		return;
	}

	const FString BuildingUniqueId = Journal->BuildingUniqueId;
	const FBuildingRepairData OldRepairData = Journal->OldRepairData;
	const TArray<FItemData> OriginalItems = Journal->OriginalItems;
	if (UBuildingItem* Item = FindBuildingItem(BuildingUniqueId))
	{
		Item->SetRepairData(OldRepairData);
		if (ABaseBuilding* Building = Cast<ABaseBuilding>(Item->Actor))
		{
			Building->SetBuildingRepairData(OldRepairData);
		}
		MarkWorldDirty();
	}

	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	const auto FinishAbort = [WeakThis, UserId, TransactionId, BuildingUniqueId, Callback](const bool bRolledBack)
	{
		if (UBuildingManagerSubsystem* Manager = WeakThis.Get())
		{
			if (!bRolledBack)
			{
				Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, UserId, TransactionId, Callback]()
				{
					if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
					{
						RetryManager->AbortBuildingRepairTransaction(UserId, TransactionId, Callback);
					}
				});
				return;
			}
			if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->PendingRepairTransactions.Remove(TransactionId);
			}
			Manager->SaveBuildingsWithRetry([WeakThis, BuildingUniqueId, Callback](const bool bSaved)
			{
				if (UBuildingManagerSubsystem* CurrentManager = WeakThis.Get())
				{
					CurrentManager->ActiveBuildingRepairTransactions.Remove(BuildingUniqueId);
					if (Callback) Callback(bSaved);
				}
			});
		}
		else if (Callback)
		{
			Callback(false);
		}
	};

	if (InventorySubsystem->HasAppliedInventoryTransaction(UserId, TransactionId))
	{
		InventorySubsystem->RollbackInventoryBatchTransaction(UserId, TransactionId, OriginalItems,
			[FinishAbort](const bool bRolledBack) { FinishAbort(bRolledBack); });
	}
	else
	{
		FinishAbort(true);
	}
}

void UBuildingManagerSubsystem::ProcessBuildingTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	FBuildingTransactionJournal* Journal = SaveGame ? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!Journal || !InventorySubsystem || !RobotPlayerIdentity::MatchesStoredKey(Journal->UserId, UserId))
	{
		ActiveBuildingTransactions.Remove(TransactionId);
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (Journal->Operation == EBuildingTransactionOperation::Remove)
	{
		UPlayerStateSubsystem* StorageSubsystem = GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>();
		if (!StorageSubsystem)
		{
			ActiveBuildingTransactions.Remove(TransactionId);
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		if (!StorageSubsystem->Server_RemoveBuildingStorage(Journal->BuildingData.UniqueId, false))
		{
			// Prepared 日志已经持久化后必须保持事务锁。箱子若正处于物品转移提交阶段，
			// 等转移结束后继续；不能清掉活动标记并留下一个永久阻断交互的待处理日志。
			const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
			ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, UserId, TransactionId, Callback]()
			{
				if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
				{
					RetryManager->ProcessBuildingTransaction(UserId, TransactionId, Callback);
				}
			});
			return;
		}
		UCraftingSubsystem* CraftingSubsystem = GetGameInstance()->GetSubsystem<UCraftingSubsystem>();
		if (!CraftingSubsystem
			|| !CraftingSubsystem->Server_RemoveBuildingCrafting(Journal->BuildingData.UniqueId, false))
		{
			// 合成完成写盘、物品转移或取消写盘尚未结束时保持建筑事务锁，结束后继续。
			const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
			ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, UserId, TransactionId, Callback]()
			{
				if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
				{
					RetryManager->ProcessBuildingTransaction(UserId, TransactionId, Callback);
				}
			});
			return;
		}
	}
	if (Journal->Phase == EBuildingTransactionPhase::InventoryCommitted)
	{
		FinishBuildingTransaction(UserId, TransactionId, Callback);
		return;
	}
	if (Journal->Phase == EBuildingTransactionPhase::Cancelled)
	{
		AbortCreateBuildingTransaction(UserId, TransactionId, Callback);
		return;
	}

	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	if (Journal->Operation == EBuildingTransactionOperation::Create)
	{
		const int32 InventorySlot = Journal->InventorySlot;
		const FString ItemId = Journal->BuildingData.ItemId;
		const int64 ItemDelta = Journal->ItemDelta;
		const int32 ItemValue = Journal->ItemValue;
		InventorySubsystem->ApplyInventoryTransaction(UserId, TransactionId, InventorySlot, ItemId, ItemDelta, ItemValue,
			[WeakThis, UserId, TransactionId, Callback](const bool bInventorySaved)
			{
				UBuildingManagerSubsystem* Manager = WeakThis.Get();
				if (!Manager)
				{
					if (Callback)
					{
						Callback(false);
					}
					return;
				}
				UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
				FBuildingTransactionJournal* CurrentJournal = CurrentSave ? CurrentSave->PendingTransactions.Find(TransactionId) : nullptr;
				if (!CurrentJournal)
				{
					Manager->ActiveBuildingTransactions.Remove(TransactionId);
					if (Callback)
					{
						Callback(false);
					}
					return;
				}
				if (!bInventorySaved)
				{
					// 创建尚未改变世界；背包扣除失败时执行可靠回滚并删除 Prepared 日志。
					Manager->AbortCreateBuildingTransaction(UserId, TransactionId, Callback);
					return;
				}

				if (!Manager->FindBuildingItem(CurrentJournal->BuildingData.UniqueId)
					&& !Manager->CreateBuilding(CurrentJournal->BuildingData.ItemId, CurrentJournal->BuildingData.Transform,
						CurrentJournal->BuildingData.ParentUniqueId, CurrentJournal->BuildingData.OwnerUserId,
						CurrentJournal->BuildingData.UniqueId, CurrentJournal->BuildingData.Duration,
						CurrentJournal->BuildingData.State, false, CurrentJournal->BuildingData.BuildStartTime,
						CurrentJournal->BuildingData.BuildTime, false, CurrentJournal->BuildingData.MaxHealth,
						CurrentJournal->BuildingData.CurrentHealth, CurrentJournal->BuildingData.ItemValue,
						CurrentJournal->BuildingData.RepairData))
				{
					Manager->AbortCreateBuildingTransaction(UserId, TransactionId, Callback);
					return;
				}
				CurrentJournal->Phase = EBuildingTransactionPhase::InventoryCommitted;
				Manager->PersistBuildingTransactionPhase(UserId, TransactionId, true, Callback);
			}, true);
		return;
	}

	if (Journal->Phase == EBuildingTransactionPhase::Prepared)
	{
		FString RemovedItemId;
		int32 RemovedItemValue = 0;
		if (FindBuildingItem(Journal->BuildingData.UniqueId)
			&& !RemoveBuilding(Journal->BuildingData.UniqueId, RemovedItemId, RemovedItemValue, false))
		{
			ActiveBuildingTransactions.Remove(TransactionId);
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
		Journal->Phase = EBuildingTransactionPhase::WorldCommitted;
		PersistBuildingTransactionPhase(UserId, TransactionId, false, Callback);
		return;
	}

	const int32 InventorySlot = Journal->InventorySlot;
	const FString ItemId = Journal->BuildingData.ItemId;
	const int64 ItemDelta = Journal->ItemDelta;
	const int32 ItemValue = Journal->ItemValue;
	InventorySubsystem->ApplyInventoryTransaction(UserId, TransactionId, InventorySlot, ItemId, ItemDelta, ItemValue,
		[WeakThis, UserId, TransactionId, Callback](const bool bInventorySaved)
		{
			UBuildingManagerSubsystem* Manager = WeakThis.Get();
			UBuildingDataSaveGame* CurrentSave = Manager ? Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()) : nullptr;
			FBuildingTransactionJournal* CurrentJournal = CurrentSave ? CurrentSave->PendingTransactions.Find(TransactionId) : nullptr;
			if (!Manager || !CurrentJournal)
			{
				if (Manager)
				{
					Manager->ActiveBuildingTransactions.Remove(TransactionId);
				}
				if (Callback)
				{
					Callback(false);
				}
				return;
			}
			if (!bInventorySaved)
			{
				Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, UserId, TransactionId, Callback]()
				{
					if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
					{
						RetryManager->ProcessBuildingTransaction(UserId, TransactionId, Callback);
					}
				});
				return;
			}
			CurrentJournal->Phase = EBuildingTransactionPhase::InventoryCommitted;
			Manager->PersistBuildingTransactionPhase(UserId, TransactionId, true, Callback);
		});
}

void UBuildingManagerSubsystem::FinishBuildingTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!InventorySubsystem)
	{
		ActiveBuildingTransactions.Remove(TransactionId);
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	const FBuildingTransactionJournal* PendingJournal = SaveGame->PendingTransactions.Find(TransactionId);
	if (!PendingJournal)
	{
		if (Callback) Callback(false);
		return;
	}
	const FBuildingTransactionJournal JournalSnapshot = *PendingJournal;
	InventorySubsystem->FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, TransactionId, Callback, JournalSnapshot](const bool bReceiptCleared)
		{
			UBuildingManagerSubsystem* Manager = WeakThis.Get();
			if (!Manager)
			{
				if (Callback)
				{
					Callback(false);
				}
				return;
			}
			if (!bReceiptCleared)
			{
				Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, UserId, TransactionId, Callback]()
				{
					if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
					{
						RetryManager->FinishBuildingTransaction(UserId, TransactionId, Callback);
					}
				});
				return;
			}
			if (UBuildingDataSaveGame* SaveGame = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				if (JournalSnapshot.Operation == EBuildingTransactionOperation::Remove
					&& !JournalSnapshot.BuildingData.SystemBuildingKey.IsEmpty())
				{
					SaveGame->SuppressedSystemBuildingKeys.Add(JournalSnapshot.BuildingData.SystemBuildingKey);
				}
				SaveGame->PendingTransactions.Remove(TransactionId);
			}
			Manager->PersistCompletedBuildingTransaction(TransactionId, Callback);
		});
}

void UBuildingManagerSubsystem::AbortCreateBuildingTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	FBuildingTransactionJournal* Journal = SaveGame ? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!Journal || !InventorySubsystem)
	{
		ActiveBuildingTransactions.Remove(TransactionId);
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	// 先持久化取消决定，再执行背包回滚。服务器若在两步之间退出，恢复逻辑也只会继续回滚，
	// 不会把已经明确取消的 Prepared 创建事务重新执行成建筑。
	if (Journal->Phase != EBuildingTransactionPhase::Cancelled)
	{
		Journal->Phase = EBuildingTransactionPhase::Cancelled;
		PersistBuildingTransactionPhase(UserId, TransactionId, false, Callback);
		return;
	}
	const int32 InventorySlot = Journal->InventorySlot;
	const FString ItemId = Journal->BuildingData.ItemId;
	const int64 ItemDelta = Journal->ItemDelta;
	const int32 ItemValue = Journal->ItemValue;
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	InventorySubsystem->RollbackInventoryTransaction(UserId, TransactionId, InventorySlot, ItemId, ItemDelta, ItemValue,
		[WeakThis, UserId, TransactionId, Callback](const bool bRolledBack)
		{
			UBuildingManagerSubsystem* Manager = WeakThis.Get();
			if (!Manager)
			{
				if (Callback)
				{
					Callback(false);
				}
				return;
			}
			if (!bRolledBack)
			{
				Manager->ScheduleBuildingTransactionRetry(TransactionId, Callback, [WeakThis, TransactionId, Callback, UserId]()
				{
					if (UBuildingManagerSubsystem* RetryManager = WeakThis.Get())
					{
						RetryManager->AbortCreateBuildingTransaction(UserId, TransactionId, Callback);
					}
				});
				return;
			}
			if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->PendingTransactions.Remove(TransactionId);
			}
			Manager->PersistAbortedBuildingTransaction(TransactionId, Callback);
		});
}

void UBuildingManagerSubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (World && World->GetTimeSeconds() - LastBuildingStateUpdateTime >= 1.0)
	{
		LastBuildingStateUpdateTime = World->GetTimeSeconds();
		UpdateBuildingStates();
		UpdateBuildingRepairs();
	}
	if (World && World->GetNetMode() != NM_Client && bBuildingsInitialized
		&& World->GetTimeSeconds() - LastDestructionRecoveryTime >= 5.0
		&& PendingDestructionJournalWrites.IsEmpty() && !bDestructionRecoveryInFlight)
	{
		LastDestructionRecoveryTime = World->GetTimeSeconds();
		if (UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()); SaveGame && !SaveGame->PendingDestroyedBuildingIds.IsEmpty())
		{
			bool bRuntimeRemoved = true;
			for (const FString& DestroyedId : SaveGame->PendingDestroyedBuildingIds)
			{
				ActiveBuildingDestructions.Add(DestroyedId);
				if (FindBuildingItem(DestroyedId) && !DestroyBuildingTreeNoDrop(DestroyedId))
				{
					bRuntimeRemoved = false;
				}
			}
			if (bRuntimeRemoved)
			{
				MarkWorldDirty();
				RecoverPendingDestructions(FRobotWriteSaveCallback());
			}
		}
	}
	if (!PendingTransactionRecoveryUsers.IsEmpty())
	{
		if (UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>())
		{
			TArray<FUniqueNetIdRepl> ReadyUsers;
			for (const TPair<FString, FUniqueNetIdRepl>& Pair : PendingTransactionRecoveryUsers)
			{
				if (InventorySubsystem->IsInventoryLoaded(Pair.Value))
				{
					ReadyUsers.Add(Pair.Value);
				}
			}
			for (const FUniqueNetIdRepl& UserId : ReadyUsers)
			{
				PendingTransactionRecoveryUsers.Remove(RobotPlayerIdentity::MakeKey(UserId));
				RecoverPendingTransactions(UserId, [this, UserId](const bool bRecovered)
				{
					if (!bRecovered)
					{
						CompleteBuildingLoad(UserId, false);
						return;
					}
					RecoverPendingRepairTransactions(UserId, [this, UserId](const bool bRepairRecovered)
					{
						CompleteBuildingLoad(UserId, bRepairRecovered);
					});
				});
			}
		}
	}
	if (PostQueue.IsEmpty())
	{
		return;
	}

	double ExpireTime = UKismetMathLibrary::UtcNow().ToUnixTimestampDecimal() + SpawnLimitTimePerTick;
	auto CheckExecuteTimeIsTooLong = [ExpireTime]
	{
		return UKismetMathLibrary::UtcNow().ToUnixTimestampDecimal() > ExpireTime;
	};

	FPostAreaItemRequest SpawnRequest;
	while (PostQueue.Dequeue(SpawnRequest))
	{
		OnSpawnFinished(SpawnRequest.Guid, SpawnRequest.Actor.Get());

		if (CheckExecuteTimeIsTooLong())
		{
			break;
		}
	}
}

bool UBuildingManagerSubsystem::CreateBuilding(const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId, const FString& OwnerUserId, const FString& ExistingUniqueId, const int64 ExistingDuration, const EBuildingState ExistingState, const bool bSaveImmediately, const int64 ExistingBuildStartTime, const int64 ExistingBuildTime, const bool bValidatePlacement, const float ExistingMaxHealth, const float ExistingCurrentHealth, const int32 ExistingItemValue, const FBuildingRepairData& ExistingRepairData, const FControlConsoleBuildingData& ExistingControlConsoleData)
{
	FBuildingConfig BuildingConfig;
	FItemConfig ItemConfig;
	if (!GetItemConfig(ItemId, ItemConfig) || !GetBuildingConfig(ItemId, BuildingConfig))
	{
		return false;
	}
	if (bValidatePlacement && !CheckCreateBuilding(ItemId, Transform, ParentUniqueId, OwnerUserId))
	{
		return false;
	}
	UBuildingItem* ParentItem = ParentUniqueId.IsEmpty() ? nullptr : FindBuildingItem(ParentUniqueId);
	FBuildingGroup* ParentGroup = ParentUniqueId.IsEmpty() ? nullptr : FindBuildingGroup(ParentUniqueId);
	if (!ParentUniqueId.IsEmpty() && (!ParentItem || !ParentGroup))
	{
		return false;
	}

	const int64 Now = GetNow();
	UBuildingItem* BuildingItem = NewObject<UBuildingItem>(this);
	const FString UniqueId = ExistingUniqueId.IsEmpty() ? GeneratedUniqueId() : ExistingUniqueId;
	if (UniqueId.IsEmpty() || FindBuildingItem(UniqueId))
	{
		return false;
	}
	if (!ExistingUniqueId.IsEmpty() && ExistingUniqueId.IsNumeric())
	{
		const int64 NumericId = FCString::Atoi64(*ExistingUniqueId);
		if (NumericId >= 0 && NumericId < MAX_int64)
		{
			NextUniqueId = FMath::Max(NextUniqueId, NumericId + 1);
		}
	}
	const int64 BuildTime = ExistingBuildTime >= 0 ? ExistingBuildTime : FMath::Max<int64>(0, BuildingConfig.Time);
	const int64 BuildStartTime = ExistingBuildStartTime > 0 ? ExistingBuildStartTime : ExistingState == EBuildingState::Complete ? Now - BuildTime : Now - FMath::Max<int64>(0, ExistingDuration);
	const float MaxHealth = ExistingMaxHealth > 0.0f ? ExistingMaxHealth : FMath::Max(1.0f, BuildingConfig.MaxHealth);
	const float CurrentHealth = ExistingCurrentHealth >= 0.0f ? FMath::Clamp(ExistingCurrentHealth, 0.0f, MaxHealth) : MaxHealth;
	BuildingItem->SetData(UniqueId, BuildingConfig, ItemConfig, Transform, BuildStartTime, BuildTime,
		ParentUniqueId, OwnerUserId, MaxHealth, CurrentHealth, ExistingItemValue, ExistingRepairData);
	FControlConsoleBuildingData InitialControlConsoleData = ExistingControlConsoleData;
	if (InitialControlConsoleData.Type == EControlConsoleBuildingType::None)
	{
		UClass* ActorClass = ItemConfig.Actor.ResolveClass();
		if (!ActorClass)
		{
			ActorClass = ItemConfig.Actor.TryLoadClass<ABaseBuilding>();
		}
		if (const ABaseBuilding* BuildingCDO = ActorClass ? Cast<ABaseBuilding>(ActorClass->GetDefaultObject()) : nullptr)
		{
			InitialControlConsoleData = BuildingCDO->GetInitialControlConsoleData();
		}
	}
	BuildingItem->SetControlConsoleData(InitialControlConsoleData);
	BuildingItem->SetState(ExistingState);
	if (ParentUniqueId.IsEmpty())
	{
		FBuildingGroup& Group = BuildingMap.FindOrAdd(UniqueId);
		Group.BuildingItem = BuildingItem;
		BuildingRootIdIndex.Add(UniqueId, UniqueId);
	}
	else
	{
		ParentGroup->ChildrenItems.Add(UniqueId, BuildingItem);
		ParentItem->AddChild(BuildingItem);
		BuildingRootIdIndex.Add(UniqueId, BuildingRootIdIndex.FindRef(ParentUniqueId));
	}
	BuildingItemIndex.Add(UniqueId, BuildingItem);
	const bool bStateChanged = CheckBuildingItemState(BuildingItem);
	if (bStateChanged && bRestoringBuildings)
	{
		MarkWorldDirty();
	}
	if (!SpawnBuilding(BuildingItem))
	{
		if (ParentUniqueId.IsEmpty())
		{
			BuildingMap.Remove(UniqueId);
		}
		else if (ParentGroup)
		{
			ParentItem->RemoveChild(BuildingItem);
			ParentGroup->ChildrenItems.Remove(UniqueId);
		}
		BuildingItemIndex.Remove(UniqueId);
		BuildingRootIdIndex.Remove(UniqueId);
		return false;
	}
	if (!bRestoringBuildings)
	{
		MarkWorldDirty();
		if (!bStateChanged && BuildingItem->GetState() == EBuildingState::Complete)
		{
			OnBuildingCompleted.Broadcast(BuildingItem->GetUniqueId(), Cast<ABaseBuilding>(BuildingItem->Actor));
		}
		if (bSaveImmediately)
		{
			SaveBuildingsWithRetry(FRobotWriteSaveCallback());
		}
	}
	return true;
}

bool UBuildingManagerSubsystem::RemoveBuilding(const FString& UniqueId, FString& ItemId, int32& NewValue, const bool bSaveImmediately, const bool bDiscardContainedItems)
{
	UBuildingItem* BuildingItem = FindBuildingItem(UniqueId);
	FBuildingGroup* Group = FindBuildingGroup(UniqueId);
	if (!BuildingItem || !Group || BuildingItem->HasChildren())
	{
		return false;
	}
	if (!bDiscardContainedItems)
	{
		if (const ABaseBuilding* Building = Cast<ABaseBuilding>(BuildingItem->Actor); Building && !Building->CanDismantleBuilding())
		{
			return false;
		}
	}
	if (UPlayerStateSubsystem* StorageSubsystem = GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
	{
		if (!StorageSubsystem->Server_RemoveBuildingStorage(UniqueId, bDiscardContainedItems))
		{
			return false;
		}
	}
	if (UCraftingSubsystem* CraftingSubsystem = GetGameInstance()->GetSubsystem<UCraftingSubsystem>())
	{
		if (!CraftingSubsystem->Server_RemoveBuildingCrafting(UniqueId, bDiscardContainedItems))
		{
			return false;
		}
	}

	ItemId = BuildingItem->GetItemId();
	NewValue = BuildingItem->GetValue();
	if (ABaseBuilding* Building = Cast<ABaseBuilding>(BuildingItem->Actor))
	{
		Building->HandleServerDismantled();
	}
	if (BuildingItem->IsChild())
	{
		if (UBuildingItem* ParentItem = FindBuildingItem(BuildingItem->GetParentUniqueId()))
		{
			ParentItem->RemoveChild(BuildingItem);
		}
		Group->ChildrenItems.Remove(UniqueId);
	}
	else
	{
		BuildingMap.Remove(UniqueId);
	}
	BuildingItem->MarkRemoved();
	DestroyBuilding(BuildingItem);
	BuildingItemIndex.Remove(UniqueId);
	BuildingRootIdIndex.Remove(UniqueId);
	if (!bRestoringBuildings)
	{
		MarkWorldDirty();
		if (bSaveImmediately)
		{
			SaveBuildingsWithRetry(FRobotWriteSaveCallback());
		}
	}
	return true;
}

void UBuildingManagerSubsystem::Client_PreviewBuilding(const FString& ItemId, const FTransform& Transform, FOnBuildingSpawned OnSpawned)
{
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_DedicatedServer || Transform.ContainsNaN())
	{
		return;
	}
	++ClientPreviewRevision;
	if (ABaseBuilding* PreviousPreview = ActiveClientPreviewBuilding.Get())
	{
		PreviousPreview->Destroy();
	}
	ActiveClientPreviewBuilding.Reset();
	const uint64 PreviewRevision = ClientPreviewRevision;
	FBuildingConfig BuildingConfig;
	FItemConfig ItemConfig;
	if (GetItemConfig(ItemId, ItemConfig) && GetBuildingConfig(ItemId, BuildingConfig))
	{
		const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
		UAsyncLoad::AsyncLoadClass(ItemConfig.Actor,
			[WeakThis, Transform, OnSpawned, ItemId, BuildingConfig, PreviewRevision](UClass* Class)
		{
			UBuildingManagerSubsystem* Manager = WeakThis.Get();
			if (!Manager || !Manager->GetWorld() || Manager->ClientPreviewRevision != PreviewRevision)
			{
				return;
			}
			if (Class == nullptr)
			{
				UE_LOG(LogTemp, Error, TEXT("道具表创建建筑的Actor路径获取失败！ ItemId: [%s]"), *ItemId);
				return;
			}
			FActorSpawnParameters SpawnParams;
			SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (AActor* Actor = Manager->GetWorld()->SpawnActor(Class, &Transform, SpawnParams))
			{
				if (ABaseBuilding* Building = Cast<ABaseBuilding>(Actor))
				{
					if (Manager->ClientPreviewRevision != PreviewRevision)
					{
						Building->Destroy();
						return;
					}
					Building->SetData(BuildingConfig, FString(), FString(), EBuildingState::Complete,
						0, 0, BuildingConfig.MaxHealth, BuildingConfig.MaxHealth);
					Building->SetReplicates(false);
					Building->SetCanBeDamaged(false);
					Building->SetActorEnableCollision(false);
					Manager->ActiveClientPreviewBuilding = Building;
					OnSpawned.ExecuteIfBound(Building);
				}
			}
		});
	}
}

void UBuildingManagerSubsystem::Client_UpdateBuildingPreview(ABaseBuilding* PreviewBuilding, const FTransform& Transform) const
{
	if (IsValid(PreviewBuilding) && PreviewBuilding == ActiveClientPreviewBuilding.Get()
		&& GetWorld() && GetWorld()->GetNetMode() != NM_DedicatedServer
		&& !Transform.ContainsNaN())
	{
		PreviewBuilding->SetActorTransform(Transform, false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void UBuildingManagerSubsystem::Client_DestroyBuildingPreview(ABaseBuilding* PreviewBuilding)
{
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	++ClientPreviewRevision;
	ABaseBuilding* PreviewToDestroy = ActiveClientPreviewBuilding.Get();
	if (IsValid(PreviewToDestroy))
	{
		PreviewToDestroy->Destroy();
	}
	ActiveClientPreviewBuilding.Reset();
}

bool UBuildingManagerSubsystem::CheckCreateBuilding(const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId, const FString& OwnerUserId, const FString& LegacyOwnerUserId) const
{
	FBuildingConfig BuildingConfig;
	const FVector Location = Transform.GetLocation();
	const FVector Scale = Transform.GetScale3D();
	if (!GetBuildingConfig(ItemId, BuildingConfig) || Transform.ContainsNaN()
		|| !FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) || !FMath::IsFinite(Location.Z)
		|| !Transform.GetRotation().IsNormalized() || !Scale.Equals(FVector::OneVector, 0.01f))
	{
		return false;
	}
	if (IsPlacementOverlapping(BuildingConfig, Transform))
	{
		return false;
	}
	if (!CheckBuildingClassPlacement(ItemId, Transform, ParentUniqueId))
	{
		return false;
	}
	if (BuildingConfig.ContainerId.IsEmpty())
	{
		return ParentUniqueId.IsEmpty();
	}
	if (IsBuildingTreeBeingDestroyed(ParentUniqueId) || IsBuildingTreeInTransaction(ParentUniqueId))
	{
		return false;
	}
	const UBuildingItem* ParentItem = FindBuildingItem(ParentUniqueId);
	if (!ParentItem || OwnerUserId.IsEmpty()
		|| (!RobotPlayerIdentity::StoredKeysMatch(ParentItem->GetOwnerUserId(), OwnerUserId)
			&& (LegacyOwnerUserId.IsEmpty()
				|| !ParentItem->GetOwnerUserId().Equals(LegacyOwnerUserId, ESearchCase::CaseSensitive)))
		|| !BuildingConfig.ContainerId.Equals(ParentItem->GetItemId(), ESearchCase::CaseSensitive)
		|| (ParentItem->GetState() != EBuildingState::Complete
			&& GetNow() - ParentItem->GetStartTime() < ParentItem->GetBuildingTime()))
	{
		return false;
	}
	const FBuildingConfig ParentConfig = ParentItem->GetBuildingConfig();
	if ((ParentConfig.MaxChildren >= 0 && ParentItem->GetChildCount() >= ParentConfig.MaxChildren)
		|| GetBuildingDepth(ParentItem) >= 10)
	{
		return false;
	}
	return true;
}

bool UBuildingManagerSubsystem::Client_CheckPlacement(const FString& ItemId, const FTransform& Transform, const FString& ParentUniqueId) const

{
	FBuildingConfig BuildingConfig;
	const FVector Location = Transform.GetLocation();
	const FVector Scale = Transform.GetScale3D();
	if (!GetWorld() || !GetBuildingConfig(ItemId, BuildingConfig) || Transform.ContainsNaN()
		|| !FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) || !FMath::IsFinite(Location.Z)
		|| !Transform.GetRotation().IsNormalized() || !Scale.Equals(FVector::OneVector, 0.01f))
	{
		return false;
	}
	if (BuildingConfig.ContainerId.IsEmpty())
	{
		return ParentUniqueId.IsEmpty() && !Client_IsPlacementOverlapping(BuildingConfig, Transform)
			&& CheckBuildingClassPlacement(ItemId, Transform, ParentUniqueId);
	}

	const ABaseBuilding* ParentActor = nullptr;
	TMap<FString, const ABaseBuilding*> BuildingsById;
	int32 ChildCount = 0;
	for (TActorIterator<ABaseBuilding> It(GetWorld()); It; ++It)
	{
		const ABaseBuilding* Building = *It;
		if (!IsValid(Building) || Building->GetUniqueId().IsEmpty())
		{
			continue;
		}
		BuildingsById.Add(Building->GetUniqueId(), Building);
		if (Building->GetUniqueId() == ParentUniqueId)
		{
			ParentActor = Building;
		}
		if (Building->GetParentUniqueId() == ParentUniqueId)
		{
			++ChildCount;
		}
	}
	if (!ParentActor || ParentActor->GetBuildingState() != EBuildingState::Complete
		|| !BuildingConfig.ContainerId.Equals(ParentActor->ItemId(), ESearchCase::CaseSensitive))
	{
		return false;
	}
	FBuildingConfig ParentConfig;
	if (!GetBuildingConfig(ParentActor->ItemId(), ParentConfig)
		|| (ParentConfig.MaxChildren >= 0 && ChildCount >= ParentConfig.MaxChildren))
	{
		return false;
	}

	int32 ParentDepth = 0;
	FString AncestorId = ParentActor->GetParentUniqueId();
	TSet<FString> VisitedIds;
	while (!AncestorId.IsEmpty())
	{
		if (VisitedIds.Contains(AncestorId) || ++ParentDepth >= 10)
		{
			return false;
		}
		VisitedIds.Add(AncestorId);
		const ABaseBuilding* const* Ancestor = BuildingsById.Find(AncestorId);
		if (!Ancestor || !*Ancestor)
		{
			return false;
		}
		AncestorId = (*Ancestor)->GetParentUniqueId();
	}
	const FVector ParentLocalLocation = ParentActor->GetActorTransform().InverseTransformPosition(Location);
	return ParentConfig.Bounds.IsValid && ParentConfig.Bounds.IsInsideOrOn(ParentLocalLocation)
		&& !Client_IsPlacementOverlapping(BuildingConfig, Transform)
		&& CheckBuildingClassPlacement(ItemId, Transform, ParentUniqueId);
}

bool UBuildingManagerSubsystem::CheckBuildingClassPlacement(const FString& ItemId, const FTransform& Transform,
	const FString& ParentUniqueId, FString* OutReason) const
{
	if (OutReason)
	{
		OutReason->Reset();
	}
	FItemConfig ItemConfig;
	if (!GetItemConfig(ItemId, ItemConfig))
	{
		return false;
	}
	UClass* ActorClass = ItemConfig.Actor.ResolveClass();
	if (!ActorClass)
	{
		ActorClass = ItemConfig.Actor.TryLoadClass<ABaseBuilding>();
	}
	const ABaseBuilding* BuildingCDO = ActorClass ? Cast<ABaseBuilding>(ActorClass->GetDefaultObject()) : nullptr;
	if (!BuildingCDO)
	{
		return false;
	}
	const ABaseBuilding* ParentBuilding = nullptr;
	if (!ParentUniqueId.IsEmpty())
	{
		if (const UBuildingItem* ParentItem = FindBuildingItem(ParentUniqueId))
		{
			ParentBuilding = Cast<ABaseBuilding>(ParentItem->Actor);
			if (!ParentBuilding)
			{
				UClass* ParentClass = ParentItem->GetActorPath().ResolveClass();
				if (!ParentClass)
				{
					ParentClass = ParentItem->GetActorPath().TryLoadClass<ABaseBuilding>();
				}
				ParentBuilding = ParentClass ? Cast<ABaseBuilding>(ParentClass->GetDefaultObject()) : nullptr;
			}
		}
	}
	FString Reason;
	const bool bAllowed = BuildingCDO->CanPlaceBuilding(GetWorld(), Transform, ParentBuilding, Reason);
	if (OutReason)
	{
		*OutReason = MoveTemp(Reason);
	}
	return bAllowed;
}

bool UBuildingManagerSubsystem::Client_IsPlacementOverlapping(const FBuildingConfig& BuildingConfig, const FTransform& Transform) const
{
	if (!GetWorld())
	{
		return true;
	}
	for (TActorIterator<ABaseBuilding> It(GetWorld()); It; ++It)
	{
		const ABaseBuilding* ExistingBuilding = *It;
		if (!IsValid(ExistingBuilding) || ExistingBuilding->GetUniqueId().IsEmpty())
		{
			continue;
		}
		FBuildingConfig ExistingConfig;
		if (!GetBuildingConfig(ExistingBuilding->ItemId(), ExistingConfig)
			|| DoConfiguredBoundsOverlap(BuildingConfig.OccupiedBounds, Transform,
				ExistingConfig.OccupiedBounds, ExistingBuilding->GetActorTransform()))
		{
			return true;
		}
	}
	return false;
}

bool UBuildingManagerSubsystem::IsPlacementOverlapping(const FBuildingConfig& BuildingConfig, const FTransform& Transform) const
{
	for (const TPair<FString, TObjectPtr<UBuildingItem>>& Pair : BuildingItemIndex)
	{
		const UBuildingItem* ExistingBuilding = Pair.Value;
		if (!ExistingBuilding || ExistingBuilding->IsRemoved())
		{
			continue;
		}
		if (DoConfiguredBoundsOverlap(BuildingConfig.OccupiedBounds, Transform,
			ExistingBuilding->GetBuildingConfig().OccupiedBounds, ExistingBuilding->GetTransform()))
		{
			return true;
		}
	}
	return false;
}

bool UBuildingManagerSubsystem::SpawnBuilding(UBuildingItem* Item)
{
	if (!Item || Item->IsRemoved() || !Item->GetActorPath().IsValid())
	{
		return false;
	}
	const FSoftClassPath SoftClassPath = Item->GetActorPath();
	const FTransform Transform = Item->GetTransform();
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	const TWeakObjectPtr<UBuildingItem> WeakItem(Item);
	UAsyncLoad::AsyncLoadClass(SoftClassPath, [WeakThis,WeakItem,Transform](UClass* Class)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		UBuildingItem* LoadedItem = WeakItem.Get();
		if (!Manager || !LoadedItem || LoadedItem->IsRemoved())
		{
			return;
		}
		if (Class == nullptr)
		{
			UE_LOG(LogTemp, Error, TEXT("道具表创建建筑的Actor路径获取失败！ ItemId: [%s]"), *LoadedItem->GetItemId());
			return;
		}
		TFunction<void(const FGuid, AActor*)> OnSpawnFinishedFunc = [WeakThis](const FGuid Guid, AActor* SpawnActor)
		{
			if (UBuildingManagerSubsystem* CallbackManager = WeakThis.Get())
			{
				CallbackManager->OnSpawnFinished(Guid, SpawnActor);
			}
		};
		TFunction<void(const FGuid)> OnDeSpawnFinishedFunc = [WeakThis](const FGuid Guid)
		{
			if (UBuildingManagerSubsystem* CallbackManager = WeakThis.Get())
			{
				CallbackManager->OnActorRelevanceEnd(Guid);
			}
		};
		UUGCPartitionSystem::Get(Manager).RegisterStreamingActor(Class, Transform, LoadedItem, LoadedItem->IsChild(), &OnSpawnFinishedFunc, &OnDeSpawnFinishedFunc);
		LoadedItem->BindChildrenAreaData();
		Manager->ItemIdMap.Add(LoadedItem->GetGuid(), LoadedItem);
		for (UBuildingItem* Child : LoadedItem->GetChildren())
		{
			Manager->SpawnBuilding(Child);
		}
	});
	return true;
}

bool UBuildingManagerSubsystem::DestroyBuilding(UBuildingItem* Item)
{
	if (!Item)
	{
		return false;
	}
	const FGuid& Guid = Item->GetGuid();

	if (Guid.IsValid() && ItemIdMap.Contains(Guid))
	{
		//先销毁Child

		for (UBuildingItem* Child : Item->GetChildren())
		{
			OnChildUnLoad(Child);
		}

		//这里UnregisterStreamingActor的传参bDestroyActor不能传True，传True意思是只删除Actor,不在GridManager中去除，到距离后还是会显示,不传是在GridManager中取消注册，Actor还是要手动销毁
		if (UUGCPartitionSystem::Get(this).UnregisterStreamingActor(Guid))
		{
			ItemIdMap.Remove(Guid);
			//UE_LOG(LogFlexPartition,Log,TEXT("DestroyArtwork : StreamingID [%s], ParentStreamingID [%s]"),*Item->StreamingID.ToString(),*Item->ParentStreamingID.ToString());

			//必须要先走Remove后走这个，这里会实际进行销毁Actor
			Item->OnItemUnload();
		}
		return true;
	}
	Item->OnItemUnload();
	return true;
}

bool UBuildingManagerSubsystem::CheckRemoveBuilding(const FString& UniqueId, const FString& OwnerUserId, const FString& LegacyOwnerUserId, bool* bOutStorageNotEmpty, bool* bOutStorageBusy, bool* bOutCraftingNotEmpty, bool* bOutCraftingBusy, bool* bOutFeatureBusy) const
{
	if (bOutStorageNotEmpty)
	{
		*bOutStorageNotEmpty = false;
	}
	if (bOutStorageBusy)
	{
		*bOutStorageBusy = false;
	}
	if (bOutCraftingNotEmpty)
	{
		*bOutCraftingNotEmpty = false;
	}
	if (bOutCraftingBusy)
	{
		*bOutCraftingBusy = false;
	}
	if (bOutFeatureBusy)
	{
		*bOutFeatureBusy = false;
	}
	const UBuildingItem* Item = FindBuildingItem(UniqueId);
	if (!Item || IsBuildingTreeBeingDestroyed(UniqueId)
		|| IsBuildingTreeInTransaction(UniqueId) || OwnerUserId.IsEmpty()
		|| (!RobotPlayerIdentity::StoredKeysMatch(Item->GetOwnerUserId(), OwnerUserId)
			&& (LegacyOwnerUserId.IsEmpty()
				|| !Item->GetOwnerUserId().Equals(LegacyOwnerUserId, ESearchCase::CaseSensitive))))
	{
		return false;
	}
	if (Item->GetRepairData().IsActive() || ActiveBuildingRepairTransactions.Contains(UniqueId))
	{
		if (bOutFeatureBusy) *bOutFeatureBusy = true;
		return false;
	}
	if (Item->HasChildren())
	{
		return false;
	}
	if (const ABaseBuilding* Building = Cast<ABaseBuilding>(Item->Actor); Building && !Building->CanDismantleBuilding())
	{
		if (bOutFeatureBusy) *bOutFeatureBusy = true;
		return false;
	}
	if (const UPlayerStateSubsystem* StorageSubsystem = GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
	{
		bool bContainsItems = false;
		bool bStorageBusy = false;
		if (!StorageSubsystem->Server_CheckBuildingStorageRemoval(UniqueId, bContainsItems, bStorageBusy))
		{
			if (bOutStorageNotEmpty)
			{
				*bOutStorageNotEmpty = bContainsItems;
			}
			if (bOutStorageBusy)
			{
				*bOutStorageBusy = bStorageBusy;
			}
			return false;
		}
	}
	if (const UCraftingSubsystem* CraftingSubsystem = GetGameInstance()->GetSubsystem<UCraftingSubsystem>())
	{
		bool bContainsItems = false;
		bool bCraftingBusy = false;
		if (!CraftingSubsystem->Server_CheckBuildingCraftingRemoval(UniqueId, bContainsItems, bCraftingBusy))
		{
			if (bOutCraftingNotEmpty)
			{
				*bOutCraftingNotEmpty = bContainsItems;
			}
			if (bOutCraftingBusy)
			{
				*bOutCraftingBusy = bCraftingBusy;
			}
			return false;
		}
	}
	return true;
}

bool UBuildingManagerSubsystem::IsBuildingInteractionBlocked(const FString& UniqueId) const
{
	return IsBuildingTreeBeingDestroyed(UniqueId) || IsBuildingTreeInTransaction(UniqueId);
}

bool UBuildingManagerSubsystem::IsBuildingRemovalPending(const FString& UniqueId) const
{
	if (UniqueId.IsEmpty() || ActiveBuildingDestructions.Contains(UniqueId)) return !UniqueId.IsEmpty();
	const UBuildingDataSaveGame* SaveGame = const_cast<UBuildingManagerSubsystem*>(this)->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame) return false;
	for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		if (Pair.Value.Operation == EBuildingTransactionOperation::Remove
			&& Pair.Value.BuildingData.UniqueId == UniqueId)
		{
			return true;
		}
	}
	return false;
}

bool UBuildingManagerSubsystem::IsBuildingTreeInTransaction(const FString& UniqueId) const
{
	if (UniqueId.IsEmpty())
	{
		return false;
	}
	const FString* TargetRootId = BuildingRootIdIndex.Find(UniqueId);
	if (!TargetRootId)
	{
		return false;
	}
	const UBuildingDataSaveGame* SaveGame = const_cast<UBuildingManagerSubsystem*>(this)->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame)
	{
		return false;
	}
	for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		const FBuildingTransactionJournal& Pending = Pair.Value;
		const FString* PendingRootId = BuildingRootIdIndex.Find(Pending.BuildingData.UniqueId);
		if (!PendingRootId && !Pending.BuildingData.ParentUniqueId.IsEmpty())
		{
			PendingRootId = BuildingRootIdIndex.Find(Pending.BuildingData.ParentUniqueId);
		}
		if (PendingRootId && *PendingRootId == *TargetRootId)
		{
			return true;
		}
	}
	return false;
}

bool UBuildingManagerSubsystem::IsBuildingTreeBeingDestroyed(const FString& UniqueId) const
{
	if (UniqueId.IsEmpty() || ActiveBuildingDestructions.IsEmpty())
	{
		return false;
	}
	const UBuildingItem* Item = FindBuildingItem(UniqueId);
	TSet<FString> VisitedIds;
	while (Item && !VisitedIds.Contains(Item->GetUniqueId()))
	{
		VisitedIds.Add(Item->GetUniqueId());
		if (ActiveBuildingDestructions.Contains(Item->GetUniqueId()))
		{
			return true;
		}
		Item = Item->GetParentUniqueId().IsEmpty() ? nullptr : FindBuildingItem(Item->GetParentUniqueId());
	}

	TArray<const UBuildingItem*> PendingNodes;
	if (const UBuildingItem* Root = FindBuildingItem(UniqueId))
	{
		PendingNodes.Add(Root);
	}
	while (!PendingNodes.IsEmpty())
	{
		const UBuildingItem* Node = PendingNodes.Pop(EAllowShrinking::No);
		if (!Node)
		{
			continue;
		}
		if (ActiveBuildingDestructions.Contains(Node->GetUniqueId()))
		{
			return true;
		}
		for (const UBuildingItem* Child : Node->GetChildren())
		{
			PendingNodes.Add(Child);
		}
	}
	return false;
}

int32 UBuildingManagerSubsystem::GetBuildingDepth(const UBuildingItem* Item) const
{
	int32 Depth = 0;
	TSet<FString> VisitedIds;
	const UBuildingItem* Current = Item;
	while (Current && !Current->GetParentUniqueId().IsEmpty())
	{
		if (VisitedIds.Contains(Current->GetUniqueId()))
		{
			return MAX_int32;
		}
		VisitedIds.Add(Current->GetUniqueId());
		Current = FindBuildingItem(Current->GetParentUniqueId());
		if (!Current)
		{
			return MAX_int32;
		}
		++Depth;
	}
	return Depth;
}

bool UBuildingManagerSubsystem::DestroyBuildingTreeNoDrop(const FString& UniqueId)
{
	UBuildingItem* Item = FindBuildingItem(UniqueId);
	if (!Item)
	{
		return false;
	}
	const TArray<UBuildingItem*> Children = Item->GetChildren();
	for (UBuildingItem* Child : Children)
	{
		if (!Child || !DestroyBuildingTreeNoDrop(Child->GetUniqueId()))
		{
			return false;
		}
	}
	FString RemovedItemId;
	int32 RemovedItemValue = 0;
	return RemoveBuilding(UniqueId, RemovedItemId, RemovedItemValue, false, true);
}

float UBuildingManagerSubsystem::ApplyBuildingDamage(const FString& UniqueId, const float DamageAmount)
{
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !FMath::IsFinite(DamageAmount) || DamageAmount <= 0.0f)
	{
		return 0.0f;
	}
	UBuildingItem* Item = FindBuildingItem(UniqueId);
	if (!Item || Item->IsRemoved() || Item->GetCurrentHealth() <= 0.0f
		|| IsBuildingTreeBeingDestroyed(UniqueId) || IsBuildingTreeInTransaction(UniqueId))
	{
		return 0.0f;
	}

	const float PreviousHealth = Item->GetCurrentHealth();
	const float AppliedDamage = FMath::Min(PreviousHealth, DamageAmount);
	const float NewHealth = PreviousHealth - AppliedDamage;
	if (NewHealth > 0.0f)
	{
		Item->SetCurrentHealth(NewHealth);
		if (ABaseBuilding* Building = Cast<ABaseBuilding>(Item->Actor))
		{
			Building->SetHealth(Item->GetCurrentHealth(), Item->GetMaxHealth());
		}
		MarkWorldDirty();
		return AppliedDamage;
	}
	if (!Item->GetBuildingConfig().RepairItemIds.IsEmpty())
	{
		Item->SetCurrentHealth(0.0f);
		if (ABaseBuilding* Building = Cast<ABaseBuilding>(Item->Actor))
		{
			Building->SetHealth(0.0f, Item->GetMaxHealth());
		}
		MarkWorldDirty();
		return AppliedDamage;
	}

	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame)
	{
		return 0.0f;
	}
	SaveGame->PendingDestroyedBuildingIds.Add(UniqueId);
	ActiveBuildingDestructions.Add(UniqueId);
	PendingDestructionJournalWrites.Add(UniqueId);
	MarkWorldDirty();
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, UniqueId, PreviousHealth](const bool bTombstoneSaved)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager)
		{
			return;
		}
		Manager->PendingDestructionJournalWrites.Remove(UniqueId);
		if (!bTombstoneSaved)
		{
			Manager->ActiveBuildingDestructions.Remove(UniqueId);
			if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->PendingDestroyedBuildingIds.Remove(UniqueId);
			}
			if (UBuildingItem* CurrentItem = Manager->FindBuildingItem(UniqueId))
			{
				CurrentItem->SetCurrentHealth(PreviousHealth);
				if (ABaseBuilding* Building = Cast<ABaseBuilding>(CurrentItem->Actor))
				{
					Building->SetHealth(PreviousHealth, CurrentItem->GetMaxHealth());
				}
			}
			Manager->MarkWorldDirty();
			if (!Manager->PendingDestructionRecoveryCallbacks.IsEmpty())
			{
				Manager->CompletePendingDestructionRecovery(false);
			}
			return;
		}
		if (!Manager->DestroyBuildingTreeNoDrop(UniqueId))
		{
			UE_LOG(LogTemp, Error, TEXT("建筑攻击销毁已写入墓碑，但运行时建筑树删除失败：UniqueId=%s"), *UniqueId);
			if (!Manager->PendingDestructionRecoveryCallbacks.IsEmpty())
			{
				Manager->CompletePendingDestructionRecovery(false);
			}
			return;
		}
		Manager->MarkWorldDirty();
		Manager->RecoverPendingDestructions(FRobotWriteSaveCallback());
	});
	// Item 保持旧生命值，确保首次写入失败后的重试快照仍可通过存档校验；活动销毁集合会拒绝后续攻击和操作。
	if (ABaseBuilding* Building = Cast<ABaseBuilding>(Item->Actor))
	{
		Building->SetHealth(0.0f, Item->GetMaxHealth());
	}
	return AppliedDamage;
}


bool UBuildingManagerSubsystem::GetBuildingRepairItemConfig(const FBuildingConfig& BuildingConfig,
	const FString& ItemId, float& OutRestoreHealth, int64& OutRepairSeconds) const
{
	OutRestoreHealth = 0.0f;
	OutRepairSeconds = 0;
	if (ItemId.IsEmpty() || !BuildingConfig.RepairItemIds.Contains(ItemId))
	{
		return false;
	}
	FItemConfig ItemConfig;
	if (!GetItemConfig(ItemId, ItemConfig)
		|| ItemConfig.Type != FString::FromInt(UItemType::BuildingRepair))
	{
		return false;
	}
	const double RestoreHealth = FCString::Atod(*ItemConfig.Data1);
	const double RepairSeconds = FCString::Atod(*ItemConfig.Data2);
	if (!FMath::IsFinite(RestoreHealth) || RestoreHealth <= 0.0
		|| !FMath::IsFinite(RepairSeconds) || RepairSeconds <= 0.0
		|| RestoreHealth > static_cast<double>(TNumericLimits<float>::Max())
		|| RepairSeconds >= static_cast<double>(MAX_int64))
	{
		return false;
	}
	OutRestoreHealth = static_cast<float>(RestoreHealth);
	OutRepairSeconds = FMath::Max<int64>(1, FMath::CeilToInt64(RepairSeconds));
	return true;
}

bool UBuildingManagerSubsystem::Client_CanStartBuildingRepair(const ABaseBuilding* Building,
	const TArray<FBuildingRepairItemRequest>& Requests) const
{
	return IsValid(Building) && Building->CanRepairBuilding()
		&& !Building->IsBuildingRepairing()
		&& Building->GetCurrentHealth() < Building->GetMaxHealth()
		&& !Requests.IsEmpty();
}

void UBuildingManagerSubsystem::Server_StartBuildingRepair(const FUniqueNetIdRepl& UserId,
	ABaseBuilding* Building, const TArray<FBuildingRepairItemRequest>& Requests, TFunction<void(bool)> Callback)
{
	UpdateBuildingRepairs();
	UBuildingItem* Item = IsValid(Building) ? FindBuildingItem(Building->GetUniqueId()) : nullptr;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client || !UserId.IsValid()
		|| !IsValid(Building) || !Item || !InventorySubsystem || !SaveGame || Requests.IsEmpty()
		|| !Building->CanRepairBuilding() || Item->GetRepairData().IsActive()
		|| Item->GetCurrentHealth() >= Item->GetMaxHealth()
		|| ActiveBuildingRepairTransactions.Contains(Item->GetUniqueId())
		|| IsBuildingTreeBeingDestroyed(Item->GetUniqueId())
		|| IsBuildingTreeInTransaction(Item->GetUniqueId()))
	{
		if (Callback) Callback(false);
		return;
	}

	const TArray<FItemData> OriginalItems = InventorySubsystem->GetItemDatas(UserId);
	TSet<int32> UsedSlots;
	TMap<FString, int64> ItemCounts;
	TArray<FBuildingRepairItemData> RepairItems;
	float PendingRestoreHealth = 0.0f;
	int64 TotalRepairSeconds = 0;
	const FBuildingConfig BuildingConfig = Item->GetBuildingConfig();
	for (const FBuildingRepairItemRequest& Request : Requests)
	{
		if (Request.InventorySlot < 0 || Request.Count <= 0 || UsedSlots.Contains(Request.InventorySlot))
		{
			if (Callback) Callback(false);
			return;
		}
		UsedSlots.Add(Request.InventorySlot);
		const FItemData* InventoryItem = OriginalItems.FindByPredicate([&Request](const FItemData& Candidate)
		{
			return Candidate.Slot == Request.InventorySlot;
		});
		if (!InventoryItem || InventoryItem->Count < Request.Count)
		{
			if (Callback) Callback(false);
			return;
		}
		float RestoreHealth = 0.0f;
		int64 RepairSeconds = 0;
		if (!GetBuildingRepairItemConfig(BuildingConfig, InventoryItem->ItemId, RestoreHealth, RepairSeconds))
		{
			if (Callback) Callback(false);
			return;
		}
		const double RestoreContribution = static_cast<double>(RestoreHealth)
			* static_cast<double>(Request.Count);
		if (!FMath::IsFinite(RestoreContribution)
			|| RestoreContribution > static_cast<double>(TNumericLimits<float>::Max())
			|| static_cast<double>(PendingRestoreHealth) + RestoreContribution
			> static_cast<double>(TNumericLimits<float>::Max())
			|| RepairSeconds > MAX_int64 / Request.Count
			|| TotalRepairSeconds > MAX_int64 - RepairSeconds * Request.Count)
		{
			if (Callback) Callback(false);
			return;
		}
		PendingRestoreHealth += static_cast<float>(RestoreContribution);
		TotalRepairSeconds += RepairSeconds * Request.Count;
		int64& ItemTotal = ItemCounts.FindOrAdd(InventoryItem->ItemId);
		if (ItemTotal > MAX_int64 - Request.Count)
		{
			if (Callback) Callback(false);
			return;
		}
		ItemTotal += Request.Count;
		FBuildingRepairItemData& RepairItem = RepairItems.AddDefaulted_GetRef();
		RepairItem.ItemId = InventoryItem->ItemId;
		RepairItem.Count = Request.Count;
		RepairItem.RestoreHealth = RestoreHealth;
		RepairItem.RepairSeconds = RepairSeconds;
	}
	if (PendingRestoreHealth <= 0.0f || TotalRepairSeconds <= 0 || TotalRepairSeconds > MAX_int64 - GetNow())
	{
		if (Callback) Callback(false);
		return;
	}

	TArray<FItemData> Changes;
	for (const TPair<FString, int64>& Pair : ItemCounts)
	{
		FItemData& Change = Changes.AddDefaulted_GetRef();
		Change.ItemId = Pair.Key;
		Change.Count = -Pair.Value;
	}
	const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	const FString BuildingUniqueId = Item->GetUniqueId();
	const FBuildingRepairData OldRepairData = Item->GetRepairData();
	const float OldHealth = Item->GetCurrentHealth();
	FBuildingRepairData NewRepairData;
	NewRepairData.bRepairing = true;
	NewRepairData.StartUnixSeconds = GetNow();
	NewRepairData.FinishUnixSeconds = NewRepairData.StartUnixSeconds + TotalRepairSeconds;
	NewRepairData.PendingRestoreHealth = PendingRestoreHealth;
	NewRepairData.Items = MoveTemp(RepairItems);

	FBuildingRepairTransactionJournal RepairJournal;
	RepairJournal.TransactionId = TransactionId;
	RepairJournal.UserId = RobotPlayerIdentity::MakeKey(UserId);
	RepairJournal.BuildingUniqueId = BuildingUniqueId;
	RepairJournal.OldRepairData = OldRepairData;
	RepairJournal.OldHealth = OldHealth;
	RepairJournal.NewRepairData = NewRepairData;
	RepairJournal.OriginalItems = OriginalItems;
	RepairJournal.Phase = EBuildingRepairTransactionPhase::Prepared;
	SaveGame->PendingRepairTransactions.Add(TransactionId, MoveTemp(RepairJournal));
	ActiveBuildingRepairTransactions.Add(BuildingUniqueId);
	MarkWorldDirty();
	const TWeakObjectPtr<UBuildingManagerSubsystem> WeakThis(this);
	SaveBuildingsWithRetry([WeakThis, UserId, TransactionId, BuildingUniqueId, Changes, Callback](const bool bPreparedSaved)
	{
		UBuildingManagerSubsystem* Manager = WeakThis.Get();
		if (!Manager)
		{
			if (Callback) Callback(false);
			return;
		}
		if (!bPreparedSaved)
		{
			if (UBuildingDataSaveGame* CurrentSave = Manager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
			{
				CurrentSave->PendingRepairTransactions.Remove(TransactionId);
			}
			Manager->ActiveBuildingRepairTransactions.Remove(BuildingUniqueId);
			if (Callback) Callback(false);
			return;
		}

		UInventorySubsystem* Inventory = Manager->GetGameInstance()
			? Manager->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
		if (!Inventory)
		{
			Manager->AbortBuildingRepairTransaction(UserId, TransactionId,
				[Callback](const bool) { if (Callback) Callback(false); });
			return;
		}
		Inventory->ApplyInventoryBatchTransaction(UserId, TransactionId, Changes,
			[WeakThis, UserId, TransactionId, BuildingUniqueId, Callback](const bool bInventorySaved)
			{
				UBuildingManagerSubsystem* CurrentManager = WeakThis.Get();
				if (!CurrentManager)
				{
					if (Callback) Callback(false);
					return;
				}
				if (!bInventorySaved)
				{
					if (UBuildingDataSaveGame* CurrentSave = CurrentManager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
					{
						CurrentSave->PendingRepairTransactions.Remove(TransactionId);
					}
					CurrentManager->MarkWorldDirty();
					CurrentManager->SaveBuildingsWithRetry([WeakThis, BuildingUniqueId, Callback](const bool)
					{
						if (UBuildingManagerSubsystem* FinalManager = WeakThis.Get())
						{
							FinalManager->ActiveBuildingRepairTransactions.Remove(BuildingUniqueId);
						}
						if (Callback) Callback(false);
					});
					return;
				}

				UBuildingDataSaveGame* CurrentSave = CurrentManager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
				FBuildingRepairTransactionJournal* Journal = CurrentSave
					? CurrentSave->PendingRepairTransactions.Find(TransactionId) : nullptr;
				UBuildingItem* CurrentItem = CurrentManager->FindBuildingItem(BuildingUniqueId);
				if (!Journal || !CurrentItem)
				{
					CurrentManager->AbortBuildingRepairTransaction(UserId, TransactionId,
						[Callback](const bool) { if (Callback) Callback(false); });
					return;
				}

				Journal->Phase = EBuildingRepairTransactionPhase::InventoryCommitted;
				CurrentItem->SetRepairData(Journal->NewRepairData);
				if (ABaseBuilding* CurrentBuilding = Cast<ABaseBuilding>(CurrentItem->Actor))
				{
					CurrentBuilding->SetBuildingRepairData(Journal->NewRepairData);
				}
				CurrentManager->MarkWorldDirty();
				CurrentManager->SaveBuildingsWithRetry([WeakThis, UserId, TransactionId, Callback](const bool bStateSaved)
				{
					UBuildingManagerSubsystem* StateManager = WeakThis.Get();
					if (!StateManager)
					{
						if (Callback) Callback(false);
						return;
					}
					if (!bStateSaved)
					{
						StateManager->AbortBuildingRepairTransaction(UserId, TransactionId,
							[Callback](const bool) { if (Callback) Callback(false); });
						return;
					}

					UBuildingDataSaveGame* StateSave = StateManager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
					FBuildingRepairTransactionJournal* StateJournal = StateSave
						? StateSave->PendingRepairTransactions.Find(TransactionId) : nullptr;
					if (!StateJournal)
					{
						StateManager->AbortBuildingRepairTransaction(UserId, TransactionId,
							[Callback](const bool) { if (Callback) Callback(false); });
						return;
					}
					StateJournal->Phase = EBuildingRepairTransactionPhase::WorldCommitted;
					StateManager->MarkWorldDirty();
					StateManager->SaveBuildingsWithRetry([WeakThis, UserId, TransactionId, Callback](const bool bPhaseSaved)
					{
						UBuildingManagerSubsystem* PhaseManager = WeakThis.Get();
						if (!PhaseManager)
						{
							if (Callback) Callback(false);
							return;
						}
						if (!bPhaseSaved)
						{
							if (UBuildingDataSaveGame* FailedSave = PhaseManager->GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl()))
							{
								if (FBuildingRepairTransactionJournal* FailedJournal = FailedSave->PendingRepairTransactions.Find(TransactionId))
								{
									FailedJournal->Phase = EBuildingRepairTransactionPhase::InventoryCommitted;
								}
							}
							PhaseManager->AbortBuildingRepairTransaction(UserId, TransactionId,
								[Callback](const bool) { if (Callback) Callback(false); });
							return;
						}
						PhaseManager->FinishBuildingRepairTransaction(UserId, TransactionId, Callback);
					});
				});
			});
	});
}

void UBuildingManagerSubsystem::UpdateBuildingRepairs()
{
	if (!bBuildingsInitialized || !GetWorld() || GetWorld()->GetNetMode() == NM_Client)
	{
		return;
	}
	const int64 Now = GetNow();
	bool bStateChanged = false;
	auto UpdateItem = [this, Now, &bStateChanged](UBuildingItem* Item)
	{
		if (!Item || !Item->GetRepairData().IsActive() || Now < Item->GetRepairData().FinishUnixSeconds)
		{
			return;
		}
		const FBuildingRepairData CompletedData = Item->GetRepairData();
		const double NewHealth = static_cast<double>(Item->GetCurrentHealth())
			+ static_cast<double>(CompletedData.PendingRestoreHealth);
		Item->SetCurrentHealth(static_cast<float>(FMath::Min(NewHealth,
			static_cast<double>(Item->GetMaxHealth()))));
		FBuildingRepairData EmptyData;
		Item->SetRepairData(EmptyData);
		if (ABaseBuilding* Building = Cast<ABaseBuilding>(Item->Actor))
		{
			Building->SetHealth(Item->GetCurrentHealth(), Item->GetMaxHealth());
			Building->SetBuildingRepairData(EmptyData);
		}
		bStateChanged = true;
	};
	for (TPair<FString, FBuildingGroup>& Pair : BuildingMap)
	{
		UpdateItem(Pair.Value.BuildingItem);
		for (TPair<FString, TObjectPtr<UBuildingItem>>& Child : Pair.Value.ChildrenItems)
		{
			UpdateItem(Child.Value);
		}
	}
	if (bStateChanged)
	{
		MarkWorldDirty();
	}
}
UBuildingItem* UBuildingManagerSubsystem::FindBuildingItem(const FString& UniqueId) const
{
	const TObjectPtr<UBuildingItem>* Item = BuildingItemIndex.Find(UniqueId);
	return Item ? Item->Get() : nullptr;
}

FBuildingGroup* UBuildingManagerSubsystem::FindBuildingGroup(const FString& UniqueId)
{
	const FString* RootId = BuildingRootIdIndex.Find(UniqueId);
	return RootId ? BuildingMap.Find(*RootId) : nullptr;
}

const FBuildingGroup* UBuildingManagerSubsystem::FindBuildingGroup(const FString& UniqueId) const
{
	const FString* RootId = BuildingRootIdIndex.Find(UniqueId);
	return RootId ? BuildingMap.Find(*RootId) : nullptr;
}

bool UBuildingManagerSubsystem::GetBuildingTransform(const FString& UniqueId, FTransform& OutTransform) const
{
	if (const UBuildingItem* Item = FindBuildingItem(UniqueId))
	{
		OutTransform = Item->GetTransform();
		return true;
	}
	return false;
}

bool UBuildingManagerSubsystem::GetBuildingDataByUniqueId(const FString& UniqueId, FBuildingData& OutData, int32& OutItemValue) const
{
	if (UBuildingItem* Item = FindBuildingItem(UniqueId))
	{
		// GetBuildingData 会根据服务器时间更新建造状态，因此这里保持单一快照来源。
		OutData = const_cast<UBuildingManagerSubsystem*>(this)->GetBuildingData(Item);
		OutItemValue = Item->GetValue();
		return true;
	}
	return false;
}

ABaseBuilding* UBuildingManagerSubsystem::GetBuildingActorByUniqueId(const FString& UniqueId) const
{
	const UBuildingItem* Item = FindBuildingItem(UniqueId);
	return Item ? Cast<ABaseBuilding>(Item->Actor) : nullptr;
}

bool UBuildingManagerSubsystem::GetDirectChildBuildingData(const FString& ParentUniqueId, TArray<FBuildingData>& OutChildren) const
{
	OutChildren.Reset();
	const FBuildingGroup* Group = FindBuildingGroup(ParentUniqueId);
	if (!Group || !Group->BuildingItem)
	{
		return false;
	}
	for (const TPair<FString, TObjectPtr<UBuildingItem>>& Pair : Group->ChildrenItems)
	{
		if (Pair.Value && !Pair.Value->IsRemoved())
		{
			OutChildren.Add(const_cast<UBuildingManagerSubsystem*>(this)->GetBuildingData(Pair.Value));
		}
	}
	return true;
}

bool UBuildingManagerSubsystem::SetBuildingControlConsoleData(const FString& UniqueId, const FControlConsoleBuildingData& Data)
{
	if (!Data.IsValidForSave())
	{
		return false;
	}
	UBuildingItem* Item = FindBuildingItem(UniqueId);
	if (!Item)
	{
		return false;
	}
	Item->SetControlConsoleData(Data);
	if (ABaseBuilding* Building = Cast<ABaseBuilding>(Item->Actor))
	{
		Building->SetControlConsoleData(Data);
	}
	MarkWorldDirty();
	return true;
}

bool UBuildingManagerSubsystem::SetBuildingItemValue(const FString& UniqueId, const int32 NewValue)
{
	UBuildingItem* Item = FindBuildingItem(UniqueId);
	if (!Item || NewValue < 0)
	{
		return false;
	}
	Item->SetValue(NewValue);
	MarkWorldDirty();
	return true;
}

bool UBuildingManagerSubsystem::SetSystemBuildingKey(const FString& UniqueId, const FString& SystemKey)
{
	UBuildingItem* Item = FindBuildingItem(UniqueId);
	if (!Item || SystemKey.IsEmpty()) return false;
	Item->SetSystemBuildingKey(SystemKey);
	MarkWorldDirty();
	return true;
}

FString UBuildingManagerSubsystem::GetItemIdByUniqueId(const FString& UniqueId) const
{
	if (const UBuildingItem* Item = FindBuildingItem(UniqueId))
	{
		return Item->GetItemId();
	}
	return FString();
}

bool UBuildingManagerSubsystem::IsBuildingItemConfigured(const FString& ItemId) const
{
	FBuildingConfig Config;
	return !ItemId.IsEmpty() && GetBuildingConfig(ItemId, Config);
}

bool UBuildingManagerSubsystem::IsBuildingItemConfiguredAsClass(const FString& ItemId, TSubclassOf<ABaseBuilding> RequiredClass) const
{
	FBuildingConfig BuildingConfig;
	FItemConfig ItemConfig;
	if (ItemId.IsEmpty() || !RequiredClass || !GetBuildingConfig(ItemId, BuildingConfig) || !GetItemConfig(ItemId, ItemConfig))
	{
		return false;
	}
	UClass* ActorClass = ItemConfig.Actor.ResolveClass();
	if (!ActorClass)
	{
		ActorClass = ItemConfig.Actor.TryLoadClass<ABaseBuilding>();
	}
	return ActorClass && ActorClass->IsChildOf(RequiredClass);
}

bool UBuildingManagerSubsystem::FindNearestCompletedBuildingTransformByClass(TSubclassOf<ABaseBuilding> RequiredClass, const FVector& ReferenceLocation, FTransform& OutTransform, TSubclassOf<ABaseBuilding>& OutBuildingClass) const
{
	OutTransform = FTransform::Identity;
	OutBuildingClass = nullptr;
	if (!RequiredClass || ReferenceLocation.ContainsNaN())
	{
		return false;
	}
	double BestDistanceSquared = TNumericLimits<double>::Max();
	for (const TPair<FString, TObjectPtr<UBuildingItem>>& Pair : BuildingItemIndex)
	{
		const UBuildingItem* Item = Pair.Value;
		if (!Item || Item->IsRemoved() || Item->GetCurrentHealth() <= 0.0f || IsBuildingInteractionBlocked(Item->GetUniqueId()))
		{
			continue;
		}
		const bool bCompleted = Item->GetState() == EBuildingState::Complete || GetNow() - Item->GetStartTime() >= Item->GetBuildingTime();
		if (!bCompleted)
		{
			continue;
		}
		const FSoftClassPath ActorPath = Item->GetActorPath();
		UClass* ActorClass = ActorPath.ResolveClass();
		if (!ActorClass)
		{
			ActorClass = ActorPath.TryLoadClass<ABaseBuilding>();
		}
		if (!ActorClass || !ActorClass->IsChildOf(RequiredClass))
		{
			continue;
		}
		const FTransform CandidateTransform = Item->GetTransform();
		if (CandidateTransform.ContainsNaN())
		{
			continue;
		}
		const double DistanceSquared = FVector::DistSquared(ReferenceLocation, CandidateTransform.GetLocation());
		if (DistanceSquared < BestDistanceSquared)
		{
			BestDistanceSquared = DistanceSquared;
			OutTransform = CandidateTransform;
			OutBuildingClass = ActorClass;
		}
	}
	return OutBuildingClass != nullptr;
}

bool UBuildingManagerSubsystem::InitBuildings(const TArray<FBuildingDatas>& Buildings)
{
	bRestoringBuildings = true;
	bool bRestoreSucceeded = true;
	for (const FBuildingDatas& Building : Buildings)
	{
		if (!CreateBuilding(Building.Building.ItemId, Building.Building.Transform, Building.Building.ParentUniqueId,
			Building.Building.OwnerUserId, Building.Building.UniqueId, Building.Building.Duration,
			Building.Building.State, false, Building.Building.BuildStartTime, Building.Building.BuildTime, false,
			Building.Building.MaxHealth, Building.Building.CurrentHealth, Building.Building.ItemValue,
			Building.Building.RepairData, Building.Building.ControlConsoleData))
		{
			UE_LOG(LogTemp, Error, TEXT("建筑存档根节点无法恢复：UniqueId=%s ItemId=%s"),
				*Building.Building.UniqueId, *Building.Building.ItemId);
			bRestoreSucceeded = false;
			continue;
		}
		if (!Building.Building.SystemBuildingKey.IsEmpty())
		{
			SetSystemBuildingKey(Building.Building.UniqueId, Building.Building.SystemBuildingKey);
		}

		TArray<FBuildingData> PendingChildren = Building.Children;
		bool bMadeProgress = true;
		while (!PendingChildren.IsEmpty() && bMadeProgress)
		{
			bMadeProgress = false;
			for (int32 Index = PendingChildren.Num() - 1; Index >= 0; --Index)
			{
				const FBuildingData& Item = PendingChildren[Index];
				if (!FindBuildingItem(Item.ParentUniqueId))
				{
					continue;
				}
				if (CreateBuilding(Item.ItemId, Item.Transform, Item.ParentUniqueId, Item.OwnerUserId,
					Item.UniqueId, Item.Duration, Item.State, false, Item.BuildStartTime, Item.BuildTime, false,
					Item.MaxHealth, Item.CurrentHealth, Item.ItemValue, Item.RepairData,
					Item.ControlConsoleData))
				{
					if (!Item.SystemBuildingKey.IsEmpty()) SetSystemBuildingKey(Item.UniqueId, Item.SystemBuildingKey);
					PendingChildren.RemoveAtSwap(Index);
					bMadeProgress = true;
				}
			}
		}
		for (const FBuildingData& InvalidItem : PendingChildren)
		{
			UE_LOG(LogTemp, Error, TEXT("建筑存档子级无法恢复：UniqueId=%s ParentUniqueId=%s ItemId=%s"),
				*InvalidItem.UniqueId, *InvalidItem.ParentUniqueId, *InvalidItem.ItemId);
			bRestoreSucceeded = false;
		}
	}
	bRestoringBuildings = false;
	if (!bRestoreSucceeded)
	{
		ClearRuntimeBuildings();
	}
	return bRestoreSucceeded;
}

void UBuildingManagerSubsystem::InitializeSystemBuildings()
{
	if (bSystemBuildingsInitialized || !bBuildingsInitialized || !bWorldBuildingConfigLoaded) return;
	bSystemBuildingsInitialized = true;
	const FPrimaryAssetId AssetId(UDataAssetName::GetRobotAssetType(), UWorldBuildingConfigDataAsset::GetDataAssetName());
	const UWorldBuildingConfigDataAsset* Asset = Cast<UWorldBuildingConfigDataAsset>(
		UAssetManager::Get().GetPrimaryAssetObject(AssetId));
	UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	if (!Asset || !SaveGame) return;
	TArray<FWorldBuildingConfig> Configs;
	Asset->GetConfigs(Configs);
	bool bChanged = false;
	for (const FWorldBuildingConfig& Config : Configs)
	{
		if (SaveGame->SuppressedSystemBuildingKeys.Contains(Config.Key)) continue;
		bool bExists = false;
		for (const TPair<FString, FBuildingGroup>& Pair : BuildingMap)
		{
			if (Pair.Value.BuildingItem && Pair.Value.BuildingItem->GetSystemBuildingKey() == Config.Key)
			{
				bExists = true;
				break;
			}
		}
		if (bExists) continue;
		FBuildingConfig BuildingConfig;
		if (!GetBuildingConfig(Config.BuildingId, BuildingConfig))
		{
			UE_LOG(LogTemp, Error, TEXT("系统建筑配置引用了无效建筑：Key=%s ItemId=%s"), *Config.Key, *Config.BuildingId);
			continue;
		}
		const EBuildingState State = BuildingConfig.Time > 0 ? EBuildingState::Building : EBuildingState::Complete;
		if (CreateBuilding(Config.BuildingId, Config.Transform, FString(), TEXT("System"), FString(), 0,
			State, false, 0, BuildingConfig.Time, false, BuildingConfig.MaxHealth, BuildingConfig.MaxHealth))
		{
			for (const TPair<FString, FBuildingGroup>& Pair : BuildingMap)
			{
				if (Pair.Value.BuildingItem && Pair.Value.BuildingItem->GetItemId() == Config.BuildingId
					&& Pair.Value.BuildingItem->GetTransform().Equals(Config.Transform))
				{
					SetSystemBuildingKey(Pair.Key, Config.Key);
					break;
				}
			}
			bChanged = true;
		}
	}
	if (bChanged) SaveBuildingsWithRetry(FRobotWriteSaveCallback());
}

void UBuildingManagerSubsystem::ClearRuntimeBuildings()
{
	for (TPair<FString, FBuildingGroup>& Pair : BuildingMap)
	{
		FBuildingGroup& Group = Pair.Value;
		for (TPair<FString, TObjectPtr<UBuildingItem>>& ChildPair : Group.ChildrenItems)
		{
			if (ChildPair.Value)
			{
				ChildPair.Value->MarkRemoved();
			}
		}
		if (Group.BuildingItem)
		{
			Group.BuildingItem->MarkRemoved();
			DestroyBuilding(Group.BuildingItem);
		}
	}
	BuildingMap.Empty();
	BuildingItemIndex.Empty();
	BuildingRootIdIndex.Empty();
	ItemIdMap.Empty();
	NextUniqueId = 0;
	bWorldDirty = false;
}

TArray<FBuildingDatas> UBuildingManagerSubsystem::GetBuildings()
{
	TArray<FBuildingDatas> Buildings;
	for (auto& Building : BuildingMap)
	{
		FBuildingDatas BuildingDatas;
		BuildingDatas.Building = GetBuildingData(Building.Value.BuildingItem);
		for (auto& Child : Building.Value.ChildrenItems)
		{
			BuildingDatas.Children.Add(GetBuildingData(Child.Value));
		}
		Buildings.Add(BuildingDatas);
	}
	return Buildings;
}

bool UBuildingManagerSubsystem::IsFinished()
{
	if (PostQueue.IsEmpty())
	{
		return UUGCPartitionSystem::Get(this).IsStreamFinished();
		//return UFlexPartitionSubsystem::Get(this).IsStreamFinished();
	}
	return false;
}

bool UBuildingManagerSubsystem::IsDespawnComplete()
{
	return UUGCPartitionSystem::Get(this).IsDeSpawnFinished();
}

int64 UBuildingManagerSubsystem::GetNow() const
{
	if (ServerCreatedUnixTime <= 0 || ServerCreatedMonotonicTime <= 0.0)
	{
		return FDateTime::UtcNow().ToUnixTimestamp();
	}
	const double ElapsedSeconds = FMath::Max(0.0, FPlatformTime::Seconds() - ServerCreatedMonotonicTime);
	return ServerCreatedUnixTime + AccumulatedServerRunSeconds + FMath::FloorToInt64(ElapsedSeconds);
}

void UBuildingManagerSubsystem::OnSpawnFinished(const FGuid Guid, AActor* SpawnActor)
{
	// SCOPE_CYCLE_COUNTER(STAT_ProcessOnSpawnFinished);

	if (SpawnActor == nullptr)
	{
		return;
	}
	if (const TSoftObjectPtr<class UBuildingItem>& Item = ItemIdMap.FindRef(Guid))
	{
		Item->Actor = SpawnActor;
		UCoreExtendUtil::SetActorTag(SpawnActor, BuildingActorTag, Item->GetUniqueId());
		if (ABaseBuilding* Building = Cast<ABaseBuilding>(SpawnActor))
		{
			Building->SetData(Item->GetBuildingConfig(), Item->GetUniqueId(), Item->GetParentUniqueId(),
				Item->GetState(), Item->GetStartTime(), Item->GetBuildingTime(), Item->GetMaxHealth(),
				Item->GetCurrentHealth());
			Building->SetBuildingRepairData(Item->GetRepairData());
			Building->SetControlConsoleData(Item->GetControlConsoleData());
			OnBuildingActorReady.Broadcast(Item->GetUniqueId(), Building);
		}
		//当前Actor有Parent
		if (Item->IsChild())
		{
			//if (FActorStreamingData* const& ParentData = UFlexPartitionSubsystem::Get(this).GetStreamingData(Item->ParentStreamingID))
			if (FUGCStreamingData* const& ParentData = UUGCPartitionSystem::Get(this).GetStreamingData(Item->ParentStreamingID))
			{
				//Parent已经创建了就直接设置
				const TWeakObjectPtr<AActor>& Parent = ParentData->Actor;
				Item->Parent = Parent.Get();
			}
		}
		Item->CheckAttachStreaming();
	}
}

void UBuildingManagerSubsystem::OnActorRelevanceEnd(const FGuid Guid)
{
	if (const TSoftObjectPtr<class UBuildingItem>& Item = ItemIdMap.FindRef(Guid))
	{
		//流送销毁的同时将Item的引用也一并置空
		Item->OnItemUnload();
	}
}

void UBuildingManagerSubsystem::OnChildUnLoad(UBuildingItem* Item)
{
	for (UBuildingItem* Child : Item->GetChildren())
	{
		OnChildUnLoad(Child);
	}

	ItemIdMap.Remove(Item->GetGuid());
	Item->OnItemUnload();
}

void UBuildingManagerSubsystem::LoadDataAssetAsync()
{
	FPrimaryAssetId AssetId(TEXT("RobotBuildingDataAsset"), FName("RobotBuildingDataAsset"));
	TArray<FPrimaryAssetId> AssetsToLoad;
	AssetsToLoad.Add(AssetId);

	// 开始异步加载，完成时回调
	UAssetManager::Get().LoadPrimaryAssets(AssetsToLoad, TArray<FName>(), FStreamableDelegate::CreateUObject(this, &UBuildingManagerSubsystem::OnDataAssetLoaded, AssetId));
	const FPrimaryAssetId WorldConfigId(UDataAssetName::GetRobotAssetType(), UWorldBuildingConfigDataAsset::GetDataAssetName());
	UAssetManager::Get().LoadPrimaryAsset(WorldConfigId, TArray<FName>(),
		FStreamableDelegate::CreateUObject(this, &UBuildingManagerSubsystem::OnWorldBuildingConfigLoaded, WorldConfigId));
}

void UBuildingManagerSubsystem::OnWorldBuildingConfigLoaded(const FPrimaryAssetId AssetId)
{
	bWorldBuildingConfigLoaded = Cast<UWorldBuildingConfigDataAsset>(UAssetManager::Get().GetPrimaryAssetObject(AssetId)) != nullptr;
	if (bBuildingsInitialized) InitializeSystemBuildings();
}

void UBuildingManagerSubsystem::OnDataAssetLoaded(FPrimaryAssetId AssetId)
{
	if (UBuildingDataAsset* LoadedDataAsset = Cast<UBuildingDataAsset>(UAssetManager::Get().GetPrimaryAssetObject(AssetId)))
	{
		BuildingDataTable = LoadedDataAsset->BuildingDataTable;
		ItemDataTable = LoadedDataAsset->ItemDataTable;
		AutoSaveIntervalSeconds = FMath::Max(0.0f, LoadedDataAsset->AutoSaveIntervalSeconds);
		AutoSaveRetryDelaySeconds = FMath::Max(0.1f, LoadedDataAsset->AutoSaveRetryDelaySeconds);
		TransactionSaveRetryCount = FMath::Max(0, LoadedDataAsset->TransactionSaveRetryCount);
		TransactionSaveRetryDelaySeconds = FMath::Max(0.0f, LoadedDataAsset->TransactionSaveRetryDelaySeconds);
		TransactionRecoveryRetryIntervalSeconds = FMath::Max(0.1f, LoadedDataAsset->TransactionRecoveryRetryIntervalSeconds);
	}

	const bool bAssetsReady = BuildingDataTable != nullptr && ItemDataTable != nullptr;
	if (bAssetsReady)
	{
		ValidateBuildingConfigs();
		Init(FUniqueNetIdRepl());
	}
	TArray<FUniqueNetIdRepl> PendingUsers;
	PendingBuildingLoadUsers.GenerateValueArray(PendingUsers);
	PendingBuildingLoadUsers.Empty();
	for (const FUniqueNetIdRepl& UserId : PendingUsers)
	{
		if (!bAssetsReady || !bBuildingsInitialized)
		{
			CompleteBuildingLoad(UserId, false);
			continue;
		}
		RecoverPendingDestructions([this, UserId](const bool bDestructionsRecovered)
		{
			if (!bDestructionsRecovered)
			{
				CompleteBuildingLoad(UserId, false);
				return;
			}
			RecoverPendingTransactions(UserId, [this, UserId](const bool bTransactionsRecovered)
			{
				if (!bTransactionsRecovered)
				{
					CompleteBuildingLoad(UserId, false);
					return;
				}
				RecoverPendingRepairTransactions(UserId, [this, UserId](const bool bRepairRecovered)
				{
					CompleteBuildingLoad(UserId, bRepairRecovered);
				});
			});
		});
	}
}

void UBuildingManagerSubsystem::ValidateBuildingConfigs()
{
	InvalidBuildingConfigIds.Empty();
	if (!BuildingDataTable || !ItemDataTable)
	{
		return;
	}
	TMap<FString, const FBuildingConfig*> ConfigsById;
	for (const FName RowName : BuildingDataTable->GetRowNames())
	{
		const FString RowId = RowName.ToString();
		const FBuildingConfig* Config = BuildingDataTable->FindRow<FBuildingConfig>(RowName, TEXT("ValidateBuildingConfigs"), false);
		if (!Config || Config->Id.IsEmpty())
		{
			InvalidBuildingConfigIds.Add(RowId);
			UE_LOG(LogTemp, Error, TEXT("建筑配置存在空 Id：RowName=%s"), *RowId);
			continue;
		}
		if (!RowId.Equals(Config->Id, ESearchCase::CaseSensitive))
		{
			InvalidBuildingConfigIds.Add(RowId);
			InvalidBuildingConfigIds.Add(Config->Id);
			UE_LOG(LogTemp, Error, TEXT("建筑配置 RowName 必须与 Id 完全一致：RowName=%s Id=%s"),
				*RowId, *Config->Id);
		}
		if (ConfigsById.Contains(Config->Id))
		{
			InvalidBuildingConfigIds.Add(Config->Id);
			UE_LOG(LogTemp, Error, TEXT("建筑配置存在重复 Id：ItemId=%s"), *Config->Id);
			continue;
		}
		ConfigsById.Add(Config->Id, Config);
		FItemConfig ItemConfig;
		if (!GetItemConfig(Config->Id, ItemConfig))
		{
			InvalidBuildingConfigIds.Add(Config->Id);
			UE_LOG(LogTemp, Error, TEXT("建筑配置缺少同 Id 道具配置：ItemId=%s"), *Config->Id);
		}
		const FVector OccupiedSize = Config->OccupiedBounds.GetSize();
		if (!Config->OccupiedBounds.IsValid || OccupiedSize.X <= KINDA_SMALL_NUMBER
			|| OccupiedSize.Y <= KINDA_SMALL_NUMBER || OccupiedSize.Z <= KINDA_SMALL_NUMBER)
		{
			InvalidBuildingConfigIds.Add(Config->Id);
			UE_LOG(LogTemp, Error, TEXT("建筑 OccupiedBounds 无效：ItemId=%s"), *Config->Id);
		}
		if (Config->Time < 0 || Config->RecycleTime < 0 || !FMath::IsFinite(Config->MaxHealth) || Config->MaxHealth < 1.0f
			|| Config->MaxChildren < -1 || !FMath::IsFinite(Config->TrapDamageValue) || Config->TrapDamageValue < 0.0f
			|| !FMath::IsFinite(Config->TrapDamageIntervalSeconds) || Config->TrapDamageIntervalSeconds < 0.05f
			|| !FMath::IsFinite(Config->TrapTriggerRadius) || Config->TrapTriggerRadius < 1.0f)
		{
			InvalidBuildingConfigIds.Add(Config->Id);
			UE_LOG(LogTemp, Error, TEXT("建筑时间、生命值、子级数量或陷阱参数配置无效：ItemId=%s"), *Config->Id);
		}
		for (const FString& RepairItemId : Config->RepairItemIds)
		{
			FItemConfig RepairItemConfig;
			const bool bHasRepairItemConfig = !RepairItemId.IsEmpty() && GetItemConfig(RepairItemId, RepairItemConfig);
			const double RestoreHealth = bHasRepairItemConfig ? FCString::Atod(*RepairItemConfig.Data1) : 0.0;
			const double RepairSeconds = bHasRepairItemConfig ? FCString::Atod(*RepairItemConfig.Data2) : 0.0;
			if (!bHasRepairItemConfig
				|| RepairItemConfig.Type != FString::FromInt(UItemType::BuildingRepair)
				|| !FMath::IsFinite(RestoreHealth) || RestoreHealth <= 0.0
				|| !FMath::IsFinite(RepairSeconds) || RepairSeconds <= 0.0)
			{
				UE_LOG(LogTemp, Error, TEXT("建筑维修道具配置无效：BuildingId=%s RepairItemId=%s，需要类型=%d且 Data1/Data2 为正数"),
					*Config->Id, *RepairItemId, UItemType::BuildingRepair);
			}
		}
	}

	for (const TPair<FString, const FBuildingConfig*>& Pair : ConfigsById)
	{
		const FBuildingConfig* Config = Pair.Value;
		if (!Config || Config->ContainerId.IsEmpty())
		{
			continue;
		}
		const FBuildingConfig* const* ParentConfig = ConfigsById.Find(Config->ContainerId);
		const FVector ParentBoundsSize = ParentConfig && *ParentConfig ? (*ParentConfig)->Bounds.GetSize() : FVector::ZeroVector;
		if (!ParentConfig || !*ParentConfig || InvalidBuildingConfigIds.Contains(Config->ContainerId)
			|| !(*ParentConfig)->Bounds.IsValid || ParentBoundsSize.X <= KINDA_SMALL_NUMBER
			|| ParentBoundsSize.Y <= KINDA_SMALL_NUMBER || ParentBoundsSize.Z <= KINDA_SMALL_NUMBER)
		{
			InvalidBuildingConfigIds.Add(Config->Id);
			UE_LOG(LogTemp, Error, TEXT("建筑父级配置或父级 Bounds 无效：ItemId=%s ContainerId=%s"),
				*Config->Id, *Config->ContainerId);
			continue;
		}
		TSet<FString> VisitedIds;
		const FBuildingConfig* Current = Config;
		int32 Depth = 0;
		while (Current && !Current->ContainerId.IsEmpty())
		{
			if (VisitedIds.Contains(Current->Id) || ++Depth > 10)
			{
				InvalidBuildingConfigIds.Add(Config->Id);
				UE_LOG(LogTemp, Error, TEXT("建筑配置存在父级循环或层级超过 10：ItemId=%s"), *Config->Id);
				break;
			}
			VisitedIds.Add(Current->Id);
			const FBuildingConfig* const* Next = ConfigsById.Find(Current->ContainerId);
			if (!Next || !*Next || InvalidBuildingConfigIds.Contains(Current->ContainerId))
			{
				InvalidBuildingConfigIds.Add(Config->Id);
				UE_LOG(LogTemp, Error, TEXT("建筑配置父级链不完整：ItemId=%s ContainerId=%s"),
					*Config->Id, *Current->ContainerId);
				break;
			}
			Current = Next ? *Next : nullptr;
		}
	}
	if (!InvalidBuildingConfigIds.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("建筑配置检查完成：%d 个配置标识被禁用。"), InvalidBuildingConfigIds.Num());
	}
}

bool UBuildingManagerSubsystem::GetBuildingConfig(const FString& ItemId, FBuildingConfig& Config) const
{
	if (BuildingDataTable && !InvalidBuildingConfigIds.Contains(ItemId))
	{
		if (const FBuildingConfig* Cfg = BuildingDataTable->FindRow<FBuildingConfig>(FName(ItemId), __FUNCTION__))
		{
			Config = *Cfg;
			return true;
		}
	}
	return false;
}

bool UBuildingManagerSubsystem::GetItemConfig(const FString& ItemId, FItemConfig& Config) const
{
	if (ItemDataTable)
	{
		if (const FItemConfig* Cfg = ItemDataTable->FindRow<FItemConfig>(FName(ItemId), __FUNCTION__))
		{
			Config = *Cfg;
			return true;
		}
	}
	return false;
}

FBuildingData UBuildingManagerSubsystem::GetBuildingData(UBuildingItem* Item)
{
	CheckBuildingItemState(Item);
	FBuildingData BuildingData;
	BuildingData.UniqueId = Item->GetUniqueId();
	BuildingData.ParentUniqueId = Item->GetParentUniqueId();
	BuildingData.ItemId = Item->GetItemId();
	BuildingData.OwnerUserId = Item->GetOwnerUserId();
	BuildingData.SystemBuildingKey = Item->GetSystemBuildingKey();
	BuildingData.Transform = Item->GetTransform();
	BuildingData.BuildStartTime = Item->GetStartTime();
	BuildingData.BuildTime = Item->GetBuildingTime();
	BuildingData.Duration = FMath::Max<int64>(0, GetNow() - Item->GetStartTime());
	BuildingData.State = Item->GetState();
	BuildingData.MaxHealth = Item->GetMaxHealth();
	BuildingData.CurrentHealth = Item->GetCurrentHealth();
	BuildingData.RepairData = Item->GetRepairData();
	BuildingData.ItemValue = Item->GetValue();
	BuildingData.ControlConsoleData = Item->GetControlConsoleData();
	return BuildingData;
}

bool UBuildingManagerSubsystem::CheckBuildingItemState(UBuildingItem* Item)
{
	if (!Item)
	{
		return false;
	}
	const EBuildingState OldState = Item->GetState();
	const int64 Elapsed = FMath::Max<int64>(0, GetNow() - Item->GetStartTime());
	Item->SetState(OldState == EBuildingState::Complete || Elapsed >= Item->GetBuildingTime()
		? EBuildingState::Complete : EBuildingState::Building);
	if (OldState != Item->GetState())
	{
		ABaseBuilding* BuildingActor = Cast<ABaseBuilding>(Item->Actor);
		if (BuildingActor)
		{
			BuildingActor->SetBuildingState(Item->GetState());
		}
		if (!bRestoringBuildings && Item->GetState() == EBuildingState::Complete)
		{
			OnBuildingCompleted.Broadcast(Item->GetUniqueId(), BuildingActor);
			if (UGameInstance* GameInstance = GetGameInstance())
			{
				if (UTaskSubsystem* Tasks = GameInstance->GetSubsystem<UTaskSubsystem>())
				{
					if (AGameStateBase* GameState = GetWorld()->GetGameState())
					{
						for (APlayerState* PlayerState : GameState->PlayerArray)
						{
							ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(PlayerState);
							if (RobotState && ((RobotState->GetPlayerAccountId().IsEmpty() == false
								&& Item->GetOwnerUserId() == RobotState->GetPlayerAccountId())
								|| RobotPlayerIdentity::MatchesStoredKey(Item->GetOwnerUserId(), RobotState->GetUniqueId())))
							{
								Tasks->Server_NotifyGameplayEvent(RobotState->GetUniqueId(),
									RobotTaskEvents::Building, Item->GetItemId());
								break;
							}
						}
					}
				}
			}
		}
		return true;
	}
	return false;
}

void UBuildingManagerSubsystem::UpdateBuildingStates()
{
	if (!bBuildingsInitialized || !GetWorld() || GetWorld()->GetNetMode() == NM_Client)
	{
		return;
	}
	bool bStateChanged = false;
	for (TPair<FString, FBuildingGroup>& Pair : BuildingMap)
	{
		bStateChanged |= CheckBuildingItemState(Pair.Value.BuildingItem);
		for (TPair<FString, TObjectPtr<UBuildingItem>>& Child : Pair.Value.ChildrenItems)
		{
			bStateChanged |= CheckBuildingItemState(Child.Value);
		}
	}
	if (bStateChanged)
	{
		MarkWorldDirty();
	}
}

void UBuildingManagerSubsystem::MarkWorldDirty()
{
	++WorldDataRevision;
	bWorldDirty = true;
	// 只登记变化，不在业务调用点写盘；统一自动保存事件会先生成一致快照再后台落盘。
	MarkSaveDataChanged(FUniqueNetIdRepl());
}

void UBuildingManagerSubsystem::SaveDirtyBuildings(const FRobotWriteSaveCallback& Callback)
{
	if (!bWorldDirty)
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}
	SaveBuildings(Callback);
}

void UBuildingManagerSubsystem::PrepareBuildingsForAutoSave()
{
	if (!bBuildingsInitialized || !bWorldDirty || !ActiveBuildingTransactions.IsEmpty()
		|| !ActiveBuildingDestructions.IsEmpty() || !ActiveBuildingRepairTransactions.IsEmpty())
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	if (UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(WorldSaveId))
	{
		SaveGame->Buildings = GetBuildings();
		SaveGame->ServerCreatedUnixTime = ServerCreatedUnixTime;
		const double CurrentRunSeconds = ServerCreatedMonotonicTime > 0.0
			? FMath::Max(0.0, FPlatformTime::Seconds() - ServerCreatedMonotonicTime) : 0.0;
		SaveGame->AccumulatedServerRunSeconds = AccumulatedServerRunSeconds + FMath::FloorToInt64(CurrentRunSeconds);
		AutoSavePreparedWorldRevision = WorldDataRevision;
	}
}

void UBuildingManagerSubsystem::OnServerAutoSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid()) return;
	if (!bBuildingsInitialized || !bWorldDirty || !ActiveBuildingTransactions.IsEmpty()
		|| !ActiveBuildingDestructions.IsEmpty() || !ActiveBuildingRepairTransactions.IsEmpty()) return;
	if (!HasUncommittedSaveData(UserId))
	{
		// 本地运行态脏标记可能来自一笔已经显式提交成功的事务；统一事件只收敛标记。
		bWorldDirty = false;
		return;
	}
	// 真正的运行态复制由统一门面紧接着调用 PrepareDataForUnifiedSave 完成。
}

void UBuildingManagerSubsystem::OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded)
{
	if (!UserId.IsValid() && bSucceeded && !HasUncommittedSaveData(UserId))
	{
		if (AutoSavePreparedWorldRevision == WorldDataRevision)
		{
			bWorldDirty = false;
			if (GetWorld()) LastAutoSaveTime = GetWorld()->GetTimeSeconds();
		}
		else
		{
			// 保存期间又有建筑运行态变化，保留到下一轮统一事件重新生成快照。
			MarkSaveDataChanged(UserId);
		}
	}
}

void UBuildingManagerSubsystem::TryAutoSaveBuildings()
{
	// 兼容旧调用点，禁止建筑模块自行写盘；统一转发给服务器调度器。
	if (UServerSubsystem* ServerSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		ServerSubsystem->RequestAutoSaveAll();
	}
}


FString UBuildingManagerSubsystem::GeneratedUniqueId()
{
	const UBuildingDataSaveGame* SaveGame = GetSaveGame<UBuildingDataSaveGame>(FUniqueNetIdRepl());
	while (NextUniqueId >= 0 && NextUniqueId < MAX_int64)
	{
		const FString Candidate = FString::Printf(TEXT("%lld"), NextUniqueId++);
		if (FindBuildingItem(Candidate))
		{
			continue;
		}
		bool bReservedByTransaction = false;
		if (SaveGame)
		{
			for (const TPair<FString, FBuildingTransactionJournal>& Pair : SaveGame->PendingTransactions)
			{
				if (Pair.Value.BuildingData.UniqueId == Candidate)
				{
					bReservedByTransaction = true;
					break;
				}
			}
		}
		if (!bReservedByTransaction)
		{
			return Candidate;
		}
	}
	UE_LOG(LogTemp, Error, TEXT("建筑 UniqueId 数值空间已经耗尽。"));
	return FString();
}
