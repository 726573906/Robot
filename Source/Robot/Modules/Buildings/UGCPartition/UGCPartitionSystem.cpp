// Fill out your copyright notice in the Description page of Project Settings.


#include "UGCPartitionSystem.h"

#include "Robot/Modules/Buildings/Data/BuildingItem.h"
#include "UGCPartitionHandle.h"

DECLARE_CYCLE_STAT(TEXT("Synchronize - Players"), STAT_SynchronizePlayer, STATGROUP_UGCPartition);
DECLARE_CYCLE_STAT(TEXT("Process - Registration"), STAT_ProcessUGCRegistrations, STATGROUP_UGCPartition);
DECLARE_CYCLE_STAT(TEXT("Process - Unregistration"), STAT_ProcessUGCUnregistrations, STATGROUP_UGCPartition);
DECLARE_CYCLE_STAT(TEXT("Synchronize - Grid sectors"), STAT_SynchronizeUGCGridSectors, STATGROUP_UGCPartition);
DECLARE_CYCLE_STAT(TEXT("Synchronize - Active actors"), STAT_ProccessActiveUGCs, STATGROUP_UGCPartition);

DECLARE_DWORD_COUNTER_STAT(TEXT("Count - Active actor"), STAT_UGCActiveActorCount, STATGROUP_UGCPartition);
DECLARE_DWORD_COUNTER_STAT(TEXT("Count - Grid"), STAT_UGCGridCount, STATGROUP_UGCPartition);

DECLARE_DELEGATE_RetVal(bool, FOnActorPreCreated)
DECLARE_DELEGATE_OneParam(FOnActorCreated, AActor* Actor);
DEFINE_LOG_CATEGORY(LogUGCPartition)

UUGCPartitionSystem& UUGCPartitionSystem::Get(UObject* WorldContextObject)
{
	const UWorld* World = WorldContextObject
		                      ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull)
		                      : GEngine->GetCurrentPlayWorld();

	checkf(World, TEXT("UUGCPartitionSystem::Get() - No valid UWorld found for the given context."));

	UUGCPartitionSystem* Subsystem = World->GetSubsystem<UUGCPartitionSystem>();

	checkf(Subsystem, TEXT("UUGCPartitionSystem::Get() - FlexPartitionSubsystem is null!"));

	return *Subsystem;
}

void UUGCPartitionSystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	if (GetWorld())
	{
		TArray<FUGCHashGridDesc> Grids = {FUGCHashGridDesc::MainGrid()}; //默认网格，也可以在配置中添加其他网格
		FUGCSetting CurrentSetting = FUGCSetting::GetDefault();
		GridMultiple = 10;


		GridManager = MakeShared<TUGCHashGridManager<FGuid>>(Grids);

		UGCPartitionHandle = UUGCPartitionHandle::CreateUGCPartitionHandle(this, UUGCPartitionHandle::StaticClass(), CurrentSetting);
	}
}

void UUGCPartitionSystem::RegisterStreamingActor(const TSubclassOf<AActor>& ActorClass, FTransform Transform, UBuildingItem* Item,
                                                 bool IsChild, TFunction<void(const FGuid Guid, AActor* SpawnActor)>* OnSpawn /*= nullptr*/, TFunction<void(const FGuid Guid)>* OnDeSpawn /*= nullptr*/)
{
	if (!GridManager) return;
	SCOPE_CYCLE_COUNTER(STAT_ProcessUGCRegistrations);

	FUGCStreamingData* NewActorStreamingData;
	if (IsChild)
	{
		FUGCStreamingData& ActorStreamingData = StreamingChildren.Add(Item->GetGuid());
		NewActorStreamingData = &ActorStreamingData;
	}
	else
	{
		FUGCStreamingData& ActorStreamingData = StreamingActors.Add(Item->GetGuid());
		NewActorStreamingData = &ActorStreamingData;
	}

	NewActorStreamingData->GridName = Item->GetGridName();
	NewActorStreamingData->ActorClass = ActorClass;
	NewActorStreamingData->Transform = Transform;
	NewActorStreamingData->Actor = Item->Actor;
	NewActorStreamingData->ChildrenGuid = Item->ChildrenGuids;
	NewActorStreamingData->ParentGUID = Item->ParentStreamingID;
	NewActorStreamingData->IsChild = IsChild;
	NewActorStreamingData->OnSpawn = OnSpawn ? *OnSpawn : nullptr;
	NewActorStreamingData->OnDeSpawn = OnDeSpawn ? *OnDeSpawn : nullptr;
	if (IsChild && NewActorStreamingData->ParentGUID.IsValid())
	{
		if (FUGCStreamingData* ParentData = GetStreamingData(NewActorStreamingData->ParentGUID))
		{
			ParentData->ChildrenGuid.AddUnique(Item->GetGuid());
			if (ParentData->Actor.IsValid())
			{
				DoActorsToActivate(Item->GetGuid(), NewActorStreamingData);
			}
		}
	}

	if (!IsChild)
	{
		if (Item->Actor)
		{
			ActiveActors.Add(Item->GetGuid()); // Actor is already spawned, track it directly
		}
		else
		{
			// Actor not spawned, register it in the spatial grid
			GridManager->Add(Item->GetGridName(), NewActorStreamingData->Transform.GetLocation(), Item->GetGuid());
		}
	}
}


bool UUGCPartitionSystem::UnregisterStreamingActor(const FGuid& Guid)
{
	if (!GridManager || !UGCPartitionHandle) return false;
	SCOPE_CYCLE_COUNTER(STAT_ProcessUGCUnregistrations);

	if (FUGCStreamingData* ActorStreamingDataPtr = StreamingActors.Find(Guid))
	{
		const FUGCStreamingData& ActorStreamingData = *ActorStreamingDataPtr;
		UnregisterStreamingChild(ActorStreamingDataPtr);
		if (ActorStreamingData.Actor.IsValid())
		{
			if (ActorStreamingData.OnDeSpawn)
			{
				ActorStreamingData.OnDeSpawn(Guid);
			}
			// Enqueue actor for despawning
			UGCPartitionHandle->EnqueueDespawnRequest(ActorStreamingData.Actor.Get());
		}
		StreamingActors.Remove(Guid);
		GridManager->Remove(Guid);
		return true;
	}
	if (FUGCStreamingData* ChildStreamingDataPtr = StreamingChildren.Find(Guid))
	{
		const FGuid ParentGuid = ChildStreamingDataPtr->ParentGUID;
		UnregisterStreamingChild(ChildStreamingDataPtr);
		if (ChildStreamingDataPtr->Actor.IsValid())
		{
			if (ChildStreamingDataPtr->OnDeSpawn)
			{
				ChildStreamingDataPtr->OnDeSpawn(Guid);
			}
			UGCPartitionHandle->EnqueueDespawnRequest(ChildStreamingDataPtr->Actor.Get());
		}
		StreamingChildren.Remove(Guid);
		if (FUGCStreamingData* ParentData = GetStreamingData(ParentGuid))
		{
			ParentData->ChildrenGuid.Remove(Guid);
		}
		return true;
	}
	return false;
}

FUGCStreamingData* UUGCPartitionSystem::GetStreamingData(const FGuid& Guid)
{
	if (FUGCStreamingData* StreamingDataPtr = StreamingActors.Find(Guid))
	{
		return StreamingDataPtr;
	}

	if (FUGCStreamingData* StreamingDataPtr = StreamingChildren.Find(Guid))
	{
		return StreamingDataPtr;
	}
	return nullptr;
}

FUGCStreamingData* UUGCPartitionSystem::GetParentData(const FGuid& Guid)
{
	if (FUGCStreamingData* StreamingDataPtr = StreamingChildren.Find(Guid))
	{
		return GetStreamingData(StreamingDataPtr->ParentGUID);
	}
	return nullptr;
}

void UUGCPartitionSystem::UnregisterStreamingChild(FUGCStreamingData* ActorStreamingDataPtr)
{
	for (const FGuid& Guid : ActorStreamingDataPtr->ChildrenGuid)
	{
		if (FUGCStreamingData* ChildStreamingDataPtr = StreamingChildren.Find(Guid))
		{
			const FUGCStreamingData& ChildStreamingData = *ChildStreamingDataPtr;
			UnregisterStreamingChild(ChildStreamingDataPtr);
			if (ChildStreamingData.Actor.IsValid())
			{
				if (ChildStreamingData.OnDeSpawn)
				{
					ChildStreamingData.OnDeSpawn(Guid);
				}
				// Enqueue actor for despawning
				UGCPartitionHandle->EnqueueDespawnRequest(ChildStreamingData.Actor.Get());
			}
			StreamingChildren.Remove(Guid);
		}
	}
}

void UUGCPartitionSystem::Deinitialize()
{
	GridManager.Reset();

	Player.Empty();

	StreamingActors.Empty();
	StreamingChildren.Empty();

	ActiveActors.Empty();

	if (UGCPartitionHandle)
	{
		UGCPartitionHandle->MarkAsGarbage();
		UGCPartitionHandle = nullptr;
	}

	Super::Deinitialize();
}

void UUGCPartitionSystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client) return;

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(TEXT("UUGCPartitionSystem::Tick"))
		UpdatePlayerSources();
		DetermineActorsToActivate();
		DetermineActorsToDeactivate();

		// Update Spawn/Despawn
		if (UGCPartitionHandle)
		{
			UGCPartitionHandle->ProcessQueues();
		}
	}

	DrawAndUpdateStats();
}

void UUGCPartitionSystem::ChangeLoading(bool IsMax) const
{
	if (!UGCPartitionHandle)
	{
		return;
	}
	FUGCSetting CurrentSetting = IsMax ? FUGCSetting::GetLoading() : FUGCSetting::GetDefault();
	if (IsMax) UGCPartitionHandle->ResetCheck();
	UGCPartitionHandle->ChangeConfig(CurrentSetting);
}

bool UUGCPartitionSystem::IsStreamFinished() const
{
	return !UGCPartitionHandle || UGCPartitionHandle->IsTaskFinished();
}

bool UUGCPartitionSystem::IsDeSpawnFinished() const
{
	return !UGCPartitionHandle || UGCPartitionHandle->IsDespawnFinished();
}

void UUGCPartitionSystem::CheckKeys(const TArray<FGuid>& Keys)
{
	if (StreamingActors.Num() > 0 && StreamingActors.Num() > Keys.Num())
	{
		TArray<FGuid> NeedDeSpawn;
		for (TPair<FGuid, FUGCStreamingData> StreamingActor : StreamingActors)
		{
			if (!Keys.Contains(StreamingActor.Key))
			{
				NeedDeSpawn.Add(StreamingActor.Key);
			}
		}

		for (FGuid& DeSpawn : NeedDeSpawn)
		{
			UnregisterStreamingActor(DeSpawn);
		}
	}
}

FName UUGCPartitionSystem::GetGridNameBySize(const float Size) const
{
	if (!GridManager) return NAME_None;
	return GridManager->FindGridBySize(Size, GridMultiple);
}

void UUGCPartitionSystem::UpdatePlayerSources()
{
	SCOPE_CYCLE_COUNTER(STAT_SynchronizePlayer);
	const UWorld* World = GetWorld();
	if (!World) return;
	TArray<FPlayerStreamingInfo> LocalViewerStreamingInfo;

	for (FConstPlayerControllerIterator PlayerIterator = World->GetPlayerControllerIterator(); PlayerIterator; ++PlayerIterator)
	{
		APlayerController* PlayerController = (*PlayerIterator).Get();
		if (!PlayerController || !PlayerController->GetPawn())
		{
			continue;
		}

		const APawn* Pawn = PlayerController->GetPawn();
		const FVector PlayerLocation = Pawn->GetActorLocation();
		const FRotator PlayerRotation = Pawn->GetActorRotation();
		LocalViewerStreamingInfo.Add(FPlayerStreamingInfo(PlayerLocation, PlayerRotation));
	}

	Player = MoveTemp(LocalViewerStreamingInfo);
}

void UUGCPartitionSystem::DetermineActorsToActivate()
{
	if (!UGCPartitionHandle) return;

	SCOPE_CYCLE_COUNTER(STAT_SynchronizeUGCGridSectors);
	TArray<FVector> RelevantLocations;
	for (const FPlayerStreamingInfo& PlayerViewInfo : Player)
	{
		RelevantLocations.Add(PlayerViewInfo.Location);
	}

	// Find actors that should be spawned
	TArray<FGuid> NewInRangeList;
	GridManager->ExtractElementsInRange(NewInRangeList, RelevantLocations);

	for (const FGuid& Guid : NewInRangeList)
	{
		FUGCStreamingData* ActorStreamingDataPtr = StreamingActors.Find(Guid);
		if (!ActorStreamingDataPtr) continue;

		DoActorsToActivate(Guid, ActorStreamingDataPtr);
		UE_LOG(LogUGCPartition, Log, TEXT("切换为显示：[Guid = %s], [Class = %s], [Transform = %s]"), *Guid.ToString(), *ActorStreamingDataPtr->ActorClass->GetName(), *ActorStreamingDataPtr->Transform.GetLocation().ToString())
		DetermineChildrenToActivate(ActorStreamingDataPtr);
	}
}

void UUGCPartitionSystem::DetermineChildrenToActivate(FUGCStreamingData* Data)
{
	for (const FGuid& Guid : Data->ChildrenGuid)
	{
		FUGCStreamingData* ActorStreamingDataPtr = StreamingChildren.Find(Guid);
		if (!ActorStreamingDataPtr) continue;
		DoActorsToActivate(Guid, ActorStreamingDataPtr);
		if (ActorStreamingDataPtr->ChildrenGuid.Num() > 0)
		{
			DetermineChildrenToActivate(ActorStreamingDataPtr);
		}
	}
}

void UUGCPartitionSystem::DoActorsToActivate(FGuid Guid, FUGCStreamingData* Data)
{
	const FOnActorCreated OnActorCreated = FOnActorCreated::CreateLambda([this, Guid](AActor* SpawnedActor)
	{
		if (!SpawnedActor) return;
		// Ensure ActorStreamingData is still valid before updating
		FUGCStreamingData* ActorStreamingPtr = GetStreamingData(Guid);
		if (!ActorStreamingPtr)
		{
			SpawnedActor->Destroy();
			return;
		}

		FUGCStreamingData& ActorStreamingData = *ActorStreamingPtr;

		if (!ActorStreamingData.IsChild)
		{
			// Retrieve Grid Description
			const FUGCHashGridDesc& GridDesc = GridManager->GetGridDesciption(ActorStreamingData.GridName);
			// Set Net Cull Distance Squared based on engine version
			const float CullDistance = FMath::Square(GridDesc.MaxRange * NetCullDistanceMultiplier);

			SpawnedActor->SetNetCullDistanceSquared(CullDistance);
		}

		if (ActorStreamingData.OnSpawn)
		{
			ActorStreamingData.OnSpawn(Guid, SpawnedActor);
		}

		ActorStreamingData.Actor = SpawnedActor;
		if (!ActorStreamingData.IsChild)
		{
			ActiveActors.Add(Guid);
		}
	});

	const FOnActorPreCreated OnActorPreCreated = FOnActorPreCreated::CreateLambda([this, Guid]
	{
		if (!GetStreamingData(Guid)) return false;
		return true;
	});

	FUGCStreamingData& ActorStreamingData = *Data;

	if (AActor* Actor = ActorStreamingData.Actor.Get())
	{
		if (ActorStreamingData.OnDeSpawn)
		{
			ActorStreamingData.OnDeSpawn(Guid);
		}

		ActorStreamingData.Actor.Reset();
		Actor->Destroy();
	}
	FUGCPartitionSpawnRequest SpawnRequest(ActorStreamingData.ActorClass, ActorStreamingData.Transform, OnActorPreCreated, OnActorCreated);
	UGCPartitionHandle->EnqueueSpawnRequest(MoveTemp(SpawnRequest));
}


void UUGCPartitionSystem::DetermineActorsToDeactivate()
{
	if (!UGCPartitionHandle) return;

	SCOPE_CYCLE_COUNTER(STAT_ProccessActiveUGCs);

	const float CurrentTime = GetWorld()->GetTimeSeconds();
	TArray<FGuid> LocalInRangeActors;

	for (const FGuid& Guid : ActiveActors)
	{
		FUGCStreamingData* ActorStreamingDataPtr = StreamingActors.Find(Guid);
		if (!ActorStreamingDataPtr) continue;
		FUGCStreamingData& ActorStreamingData = *ActorStreamingDataPtr;

		if (CurrentTime <= ActorStreamingDataPtr->TargetTimeStamp)
		{
			LocalInRangeActors.Add(Guid);
			continue;
		}
		AActor* Actor = ActorStreamingData.Actor.Get();
		if (!Actor)
		{
			continue;
		}

		if (!GridManager->IsLocationWithinGridRadius(ActorStreamingDataPtr->GridName, ActorStreamingDataPtr->Transform.GetLocation()))
		{
			UE_LOG(LogUGCPartition, Log, TEXT("切换为隐藏：[Guid = %s], [Class = %s], [Transform = %s]"), *Guid.ToString(), *ActorStreamingDataPtr->ActorClass->GetName(), *ActorStreamingDataPtr->Transform.GetLocation().ToString())
			DetermineChildrenToDeactivate(ActorStreamingDataPtr);
			DoActorsToDeactivate(Guid, ActorStreamingDataPtr);
			GridManager->Add(ActorStreamingDataPtr->GridName, ActorStreamingDataPtr->Transform.GetLocation(), Guid);
		}

		const FUGCHashGridDesc& GridDesc = GridManager->GetGridDesciption(ActorStreamingData.GridName);
		ActorStreamingData.TargetTimeStamp = CurrentTime + GridDesc.OutRangeHysteresis;
		ActorStreamingData.Transform = Actor->GetActorTransform();
		LocalInRangeActors.Add(Guid);
	}
	ActiveActors = MoveTemp(LocalInRangeActors);
}

void UUGCPartitionSystem::DetermineChildrenToDeactivate(FUGCStreamingData* Data)
{
	for (const FGuid& Guid : Data->ChildrenGuid)
	{
		if (FUGCStreamingData* ActorStreamingDataPtr = StreamingChildren.Find(Guid))
		{
			if (ActorStreamingDataPtr->ChildrenGuid.Num() > 0)
			{
				DetermineChildrenToDeactivate(ActorStreamingDataPtr);
			}
			DoActorsToDeactivate(Guid, ActorStreamingDataPtr);
		}
	}
}

void UUGCPartitionSystem::DoActorsToDeactivate(const FGuid Guid, FUGCStreamingData* Data) const
{
	FUGCStreamingData& ActorStreamingData = *Data;
	if (ActorStreamingData.OnDeSpawn)
	{
		ActorStreamingData.OnDeSpawn(Guid);
	}
	AActor* Actor = ActorStreamingData.Actor.Get();
	ActorStreamingData.Actor.Reset();
	UGCPartitionHandle->EnqueueDespawnRequest(Actor);
}

void UUGCPartitionSystem::DrawAndUpdateStats()
{
	if (!GEngine || !GetWorld() || !GridManager || IsRunningDedicatedServer()) return;

	SET_DWORD_STAT(STAT_UGCActiveActorCount, ActiveActors.Num());
	SET_DWORD_STAT(STAT_UGCGridCount, GridManager->GetGridCount());
}

