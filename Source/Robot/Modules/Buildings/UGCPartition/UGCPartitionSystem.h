
#pragma once

#include "CoreMinimal.h"
#include "UGCPartitionHashGrid.h"
#include "Subsystems/WorldSubsystem.h"
#include "UGCPartitionSystem.generated.h"
class UBuildingItem;
DECLARE_STATS_GROUP(TEXT("UGCPartitionStats"), STATGROUP_UGCPartition, STATCAT_Advanced);

DECLARE_LOG_CATEGORY_EXTERN(LogUGCPartition, Log, All);

USTRUCT()
struct FPlayerStreamingInfo
{
	GENERATED_BODY()

	FVector Location;
	FRotator Rotation;

	FPlayerStreamingInfo() = default;

	FPlayerStreamingInfo(FVector InLocation, FRotator InRotation) : Location(InLocation), Rotation(InRotation)
	{
	}
};

USTRUCT()
struct FUGCStreamingData
{
	GENERATED_BODY()

	UPROPERTY()
	FName GridName = NAME_None;

	UPROPERTY()
	TSubclassOf<AActor> ActorClass;

	UPROPERTY()
	FTransform Transform;

	TWeakObjectPtr<AActor> Actor;

	float TargetTimeStamp = 0.f;

	UPROPERTY()
	FGuid ParentGUID;

	UPROPERTY()
	TArray<FGuid> ChildrenGuid;

	bool IsChild = false;

	TFunction<void(const FGuid Guid, AActor* SpawnActor)> OnSpawn = nullptr;

	TFunction<void(const FGuid Guid)> OnDeSpawn = nullptr;
};


/**
 * 
 */
UCLASS()
class ROBOT_API UUGCPartitionSystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UUGCPartitionSystem& Get(UObject* WorldContextObject = nullptr);

	void RegisterStreamingActor(const TSubclassOf<AActor>& ActorClass, FTransform Transform, UBuildingItem* Item, bool IsChild = false,
	                            TFunction<void(const FGuid Guid, AActor* SpawnActor)>* OnSpawn = nullptr, TFunction<void(const FGuid Guid)>* OnDeSpawn = nullptr);

	bool UnregisterStreamingActor(const FGuid& Guid);

	FUGCStreamingData* GetStreamingData(const FGuid& Guid);

	FUGCStreamingData* GetParentData(const FGuid& Guid);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return true; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UUGCPartitionSystem, STATGROUP_Tickables); }

	void ChangeLoading(bool IsMax) const;

	bool IsStreamFinished() const;

	bool IsDeSpawnFinished() const;

	void CheckKeys(const TArray<FGuid>& Keys);

	FName GetGridNameBySize(const float Size) const;

protected:
	void UpdatePlayerSources();
	void DetermineActorsToActivate();
	void DetermineActorsToDeactivate();

	void UnregisterStreamingChild(FUGCStreamingData* ActorStreamingDataPtr);

	void DetermineChildrenToActivate(FUGCStreamingData* Data);
	void DoActorsToActivate(FGuid Guid, FUGCStreamingData* Data);

	void DetermineChildrenToDeactivate(FUGCStreamingData* Data);
	void DoActorsToDeactivate(const FGuid Guid, FUGCStreamingData* Data) const;

	void DrawAndUpdateStats();

private:
	UPROPERTY()
	TObjectPtr<class UUGCPartitionHandle> UGCPartitionHandle;

	TSharedPtr<TUGCHashGridManager<FGuid>> GridManager;

	int32 GridMultiple = 10;

	UPROPERTY()
	TMap<FGuid, FUGCStreamingData> StreamingActors;

	UPROPERTY()
	TMap<FGuid, FUGCStreamingData> StreamingChildren;

	TArray<FGuid> ActiveActors;

	TArray<FPlayerStreamingInfo> Player;

	float NetCullDistanceMultiplier = 1.1f;
};
