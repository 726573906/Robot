
#pragma once

#include "CoreMinimal.h"
#include "Cfgs/MapConfig.h"
#include "Engine/TimerHandle.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "MapManagerSubsystem.generated.h"

class APlayerController;
class ULoadingProcessTask;
class ULevelStreamingDynamic;
class USceneComponent;
class UDataTable;

UCLASS(Config=Game, DefaultConfig)
class ROBOT_API UMapManagerSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TSoftObjectPtr<UDataTable> Map;
	UPROPERTY(Transient)
	TMap<FName, ULevelStreamingDynamic*> LoadedLevels;
	TMap<FName, TWeakObjectPtr<USceneComponent>> DungeonEntryPoints;
	TSet<FName> UnloadingLevels;
	bool bMapConfigLoadComplete = false;
	bool bMapConfigLoadSucceeded = false;
	bool GetMapConfig(const FName& MapId, FMapConfig& MapConfig) const;

	void LoadDataAssetAsync();
	void OnDataAssetLoaded(FPrimaryAssetId AssetId);

	void CheckWorldCompleted(ULevelStreamingDynamic* Level, bool IsFirst, TFunction<void(bool bSuccess)> OnFinished);
	void CheckWorldCompletedInternal(TWeakObjectPtr<ULevelStreamingDynamic> Level, double Deadline,
		TFunction<void(bool bSuccess)> OnFinished);
	void CheckWorldUnloadedInternal(FName MapId, TWeakObjectPtr<ULevelStreamingDynamic> Level, double Deadline,
		TFunction<void(bool bSuccess)> OnFinished);
	bool IssueUnloadRequest(FName MapId);
	void CleanupUnloadTracking(FName MapId, bool bRemoveLoadedLevel);
	void ScheduleFailedUnloadRetry(FName MapId);
	bool IsWorldComplete();
	UPROPERTY(Config, EditAnywhere, Category="Map|Streaming", meta=(ClampMin="1.0", ClampMax="300.0"))
	float MapLoadTimeoutSeconds = 60.0f;
	UPROPERTY(Config, EditAnywhere, Category="Map|Streaming", meta=(ClampMin="0.1", ClampMax="10.0"))
	float UnloadRetryIntervalSeconds = 1.0f;
	UPROPERTY(Config, EditAnywhere, Category="Map|Streaming", meta=(ClampMin="1", ClampMax="100"))
	int32 MaxUnloadRequestAttempts = 10;
	UPROPERTY(Config, EditAnywhere, Category="Map|Streaming", meta=(ClampMin="1.0", ClampMax="300.0"))
	float FailedUnloadRetryDelaySeconds = 5.0f;
	TMap<FName, int32> UnloadRequestAttempts;
	TMap<FName, double> NextUnloadRequestTimes;
	TMap<FName, FTimerHandle> FailedUnloadRetryTimers;

	UPROPERTY()
	ULoadingProcessTask* LoadingTask = nullptr;

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	bool GetMapStartPoint(const FName& MapId, FVector& Location, FRotator& Rotation) const;
	void RegisterDungeonEntryPoint(FName MapId, USceneComponent* EntryPoint);
	void UnregisterDungeonEntryPoint(FName MapId, const USceneComponent* EntryPoint);
	bool GetDungeonReconnectPoint(FName MapId, FTransform& OutTransform) const;
	bool LoadMap(const FName& MapId);
	void CheckLevelLoad(const FName& MapId, TFunction<void(bool bSuccess)> OnFinished);
	void CheckLevelUnload(const FName& MapId, TFunction<void(bool bSuccess)> OnFinished);
	bool IsMapConfigReady() const { return bMapConfigLoadComplete && bMapConfigLoadSucceeded; }
	ULoadingProcessTask* ShowLoadingScreen(const FName& MapId);
	void HideLoadingScreen(ULoadingProcessTask* Task);
	bool UnLoadMap(const FName& MapId);
	/** 客户端卸载最终失败时取消后台重试，并把仍受追踪的关卡恢复为加载可见状态。 */
	bool RestoreMapAfterFailedUnload(const FName& MapId);
	void Server_TryUnloadMap(const FName& MapId, const APlayerController* IgnoredController = nullptr);
};
