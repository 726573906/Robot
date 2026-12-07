
#pragma once

#include "CoreMinimal.h"
#include "UGCPartitionHashGrid.h"
#include "UObject/Object.h"
#include "UGCPartitionHandle.generated.h"

DECLARE_DELEGATE_RetVal(bool, FOnUGCPreCreated);
DECLARE_DELEGATE_OneParam(FOnUGCCreated, AActor* Actor);
USTRUCT()
struct FUGCPartitionSpawnRequest
{
	GENERATED_BODY()

	TSubclassOf<AActor> ActorClass;
	FTransform Transform;
	FOnUGCPreCreated OnActorPreCreated;
	FOnUGCCreated OnActorCreated;
	FUGCPartitionSpawnRequest() = default;
	FUGCPartitionSpawnRequest(TSubclassOf<AActor> InActorClass, const FTransform& InTransform, const FOnUGCPreCreated& InOnActorPreCreated, const FOnUGCCreated& InOnActorCreated)
		: ActorClass(InActorClass), Transform(InTransform), OnActorPreCreated(InOnActorPreCreated), OnActorCreated(InOnActorCreated) {}

};

/**
 * 
 */
UCLASS()
class ROBOT_API UUGCPartitionHandle : public UObject
{
	GENERATED_BODY()
public:
	static UUGCPartitionHandle* CreateUGCPartitionHandle(UObject* Outer, TSubclassOf<UUGCPartitionHandle> HandleClass, FUGCSetting Setting);

	FORCEINLINE void EnqueueSpawnRequest(FUGCPartitionSpawnRequest&& SpawnRequest) { SpawnQueue.Enqueue(SpawnRequest); }
	FORCEINLINE void EnqueueDespawnRequest(AActor* Actor) { DespawnQueue.Enqueue(Actor); }

	void ProcessQueues();
	
	virtual UWorld* GetWorld() const override;

	FORCEINLINE void ChangeConfig(const FUGCSetting Setting){CurrentSetting = Setting;};
	FORCEINLINE void ResetCheck()
	{
		LastCheckTime = 0.f;
		CheckTimes = false;
	};

	bool IsTaskFinished();

	bool IsDespawnFinished() const;
	
protected:
	UFUNCTION(BlueprintNativeEvent, Category = "UGC Partition", meta = (AutoCreateRefTerm = "Transform"))
	AActor* SpawnActorInstance(TSubclassOf<AActor> ActorClass, const FTransform& Transform);
	virtual AActor* SpawnActorInstance_Implementation(TSubclassOf<AActor> ActorClass, const FTransform& Transform);
	
	UFUNCTION(BlueprintNativeEvent, Category = "UGC Partition")
	bool DespawnActorInstance(AActor* Actor);
	bool DespawnActorInstance_Implementation(AActor* Actor);

	void ProcessSpawnQueue(const TFunction<bool()>& CheckExecuteTimeIsTooLong);
	void ProcessDespawnQueue(const TFunction<bool()>& CheckExecuteTimeIsTooLong);

	static double GetTime();

	bool CanReturnFinish()
	{
		if (!CheckTimes)
		{
			CheckTimes = true;
			LastCheckTime = GetWorld()->GetTimeSeconds();
			return false;
		}
		if (GetWorld()->GetTimeSeconds() - LastCheckTime >= 3.f) return true;
		return false;
	};
	
private:
	UPROPERTY()
	TObjectPtr<class UWorldPartitionSubsystem> WorldPartitionSubsystem;
	
	UPROPERTY()
	TObjectPtr<class UUGCPartitionSystem> UGCPartitionSubsystem;

	FUGCSetting CurrentSetting;
	
	TQueue<FUGCPartitionSpawnRequest> SpawnQueue;
	TQueue<TWeakObjectPtr<AActor>> DespawnQueue;
	
	UPROPERTY()
	bool CheckTimes = false;

	UPROPERTY()
	float LastCheckTime = 0.f;
};
