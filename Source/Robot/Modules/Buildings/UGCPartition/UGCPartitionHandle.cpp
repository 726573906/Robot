// Fill out your copyright notice in the Description page of Project Settings.


#include "UGCPartitionHandle.h"
#include "UGCPartitionSystem.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Kismet/KismetMathLibrary.h"

DECLARE_CYCLE_STAT(TEXT("Process - Spawn"), STAT_ProcessSpawns, STATGROUP_UGCPartition);
DECLARE_CYCLE_STAT(TEXT("Process - Despawn"), STAT_ProcessDespawns, STATGROUP_UGCPartition);

UUGCPartitionHandle* UUGCPartitionHandle::CreateUGCPartitionHandle(UObject* Outer,
                                                                   TSubclassOf<UUGCPartitionHandle> HandleClass, FUGCSetting Setting)
{
	UUGCPartitionHandle* NewFlexPartitionHandle = NewObject<UUGCPartitionHandle>(Outer, HandleClass);
	checkf(NewFlexPartitionHandle, TEXT("ERROR: [%i] %hs:\n 'NewObject<UUGCPartitionHandle>' failed!."), __LINE__, __FUNCTION__);
	NewFlexPartitionHandle->CurrentSetting = Setting;

	if (const UWorld* World = NewFlexPartitionHandle->GetWorld())
	{
		NewFlexPartitionHandle->WorldPartitionSubsystem = World->GetSubsystem<UWorldPartitionSubsystem>();
	}
	
	return NewFlexPartitionHandle;
}

void UUGCPartitionHandle::ProcessQueues()
{
	if (UGCPartitionSubsystem == nullptr)
	{
		UGCPartitionSubsystem = &UUGCPartitionSystem::Get(this);
	}
	
	double ExpireTime = GetTime() + CurrentSetting.MaxSpawnTimePerTick;
	auto CheckExecuteTimeIsTooLong = [ExpireTime]
	{
		return GetTime() > ExpireTime;
	};
	
	ProcessSpawnQueue(CheckExecuteTimeIsTooLong);
	ProcessDespawnQueue(CheckExecuteTimeIsTooLong);
}

UWorld* UUGCPartitionHandle::GetWorld() const
{
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return nullptr;
	}

	if (UObject* Outer = GetOuter())
	{
		return Outer->GetWorld();
	}

	return nullptr;
}

bool UUGCPartitionHandle::IsTaskFinished()
{
	if (SpawnQueue.IsEmpty() && DespawnQueue.IsEmpty()) return CanReturnFinish();
	if (CheckTimes) ResetCheck();
	return false;
}

bool UUGCPartitionHandle::IsDespawnFinished() const
{
	return DespawnQueue.IsEmpty();
}

void UUGCPartitionHandle::ProcessSpawnQueue(const TFunction<bool()>& CheckExecuteTimeIsTooLong)
{
	SCOPE_CYCLE_COUNTER(STAT_ProcessSpawns);

	// Track how many actors have been spawned this tick
	int32 SpawnCount = 0;
	FUGCPartitionSpawnRequest SpawnRequest;

	while (SpawnCount < CurrentSetting.MaxSpawnPerTick && SpawnQueue.Dequeue(SpawnRequest))
	{
		SpawnCount++;

		//要先确认正在创建的UGC还没有被取消注册
		if (SpawnRequest.OnActorPreCreated.IsBound() && !SpawnRequest.OnActorPreCreated.Execute())
		{
			continue;
		}

		if (AActor* SpawnedActor = SpawnActorInstance(SpawnRequest.ActorClass, SpawnRequest.Transform))
		{
			// Execute the callback for the spawned actor
			if (SpawnRequest.OnActorCreated.IsBound())
			{
				SpawnRequest.OnActorCreated.Execute(SpawnedActor);
			}
		} else
		{
			UE_LOG(LogActor, Error, TEXT("SpawnActorInstance失败：[ActorClass = %s]，[Transform = %s]"), *SpawnRequest.ActorClass->GetName(), *SpawnRequest.Transform.ToString())
		}

		if (CheckExecuteTimeIsTooLong())
		{
			break;
		}
	}
}

void UUGCPartitionHandle::ProcessDespawnQueue(const TFunction<bool()>& CheckExecuteTimeIsTooLong)
{
	SCOPE_CYCLE_COUNTER(STAT_ProcessDespawns);

	int32 DespawnCount = 0;
	TWeakObjectPtr<AActor> WeakActor;

	while (DespawnCount < CurrentSetting.MaxDespawnPerTick && DespawnQueue.Dequeue(WeakActor))
	{
		DespawnCount++;

		if (AActor* Actor = WeakActor.Get()) // Ensure the actor is still valid
		{
			DespawnActorInstance(Actor);
		}

		if (CheckExecuteTimeIsTooLong())
		{
			break;
		}
	}
}


AActor* UUGCPartitionHandle::SpawnActorInstance_Implementation(TSubclassOf<AActor> ActorClass,
	const FTransform& Transform)
{
	UWorld* World = GetWorld();
	if (!World || !ActorClass) return nullptr;

	FActorSpawnParameters SpawnParams;
	SpawnParams.OverrideLevel = World->PersistentLevel; // Always keep new objects on Persistent Level
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;

	SpawnParams.bNoFail = true;

	AActor* NewActor = World->SpawnActor<AActor>(ActorClass, Transform, SpawnParams);
	if (NewActor)
	{
		// Apply the correct scale
		NewActor->SetActorScale3D(Transform.GetScale3D());

		// If the spawned actor is a Pawn, ensure it has a controller
		if (APawn* Pawn = Cast<APawn>(NewActor))
		{
			if (!Pawn->Controller)
			{
				Pawn->SpawnDefaultController(); // Spawn default AI controller if necessary
			}
		}
	}

	return NewActor;
}

bool UUGCPartitionHandle::DespawnActorInstance_Implementation(AActor* Actor)
{
	if (!Actor) return false;

	// Destroy attached actor
	TArray<AActor*> AttachedActors;
	Actor->GetAttachedActors(AttachedActors, true);
	for (AActor*& AttachedActor : AttachedActors)
	{
		AttachedActor->Destroy();
	}

	return Actor->Destroy();
}



double UUGCPartitionHandle::GetTime()
{
	return UKismetMathLibrary::UtcNow().GetTicks() / 10000;
}
