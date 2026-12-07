
#pragma once

#include "CoreMinimal.h"
#include "ModularGameState.h"
#include "Robot/Modules/WeatherTime/WeatherTimeTypes.h"
#include "RobotGameState.generated.h"
class UBaseSaveGame;
class USaveGameComponent;
class UBaseGameLayer;
/**
 * 
 */
UCLASS(Config = Game)
class ROBOT_API ARobotGameState : public AModularGameStateBase
{
	GENERATED_BODY()

public:
	ARobotGameState(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void PreInitializeComponents() override;

protected:
	UPROPERTY(Replicated)
	float ServerFPS;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="World Time")
	double WorldTimeSnapshotSeconds = 0.0;
	UPROPERTY(Replicated)
	double WorldTimeSnapshotServerSeconds = 0.0;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="World Time")
	bool bWorldTimeRunning = false;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="World Time")
	bool bWorldTimeInitialized = false;
	UPROPERTY(ReplicatedUsing=OnRep_WorldCalendarSnapshot, BlueprintReadOnly, Category="World Time")
	FWorldCalendarSnapshot WorldCalendarSnapshot;

public:
	void Init() const;
	void Server_SetWorldTimeSnapshot(double InTotalSeconds, bool bInRunning, bool bInInitialized,
		const FWorldCalendarSnapshot& InCalendarSnapshot, bool bForceNetUpdate = false);
	/** 客户端使用同步的服务器世界时间外推，服务端返回同一快照语义。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	double GetSynchronizedWorldTimeSeconds() const;
	/** 查询或计算 IsWorldTimeInitialized。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	bool IsWorldTimeInitialized() const { return bWorldTimeInitialized; }
	/** 查询或计算 GetWorldCalendarSnapshot。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	FWorldCalendarSnapshot GetWorldCalendarSnapshot() const { return WorldCalendarSnapshot; }

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnWorldCalendarChanged,
		const FWorldCalendarSnapshot&, CalendarSnapshot);
	/** OnWorldCalendarChanged 事件委托。 */
	UPROPERTY(BlueprintAssignable, Category="World Time")
	FOnWorldCalendarChanged OnWorldCalendarChanged;

private:
	UFUNCTION()
	void OnRep_WorldCalendarSnapshot();
};
