
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "WeatherTimeTypes.h"
#include "TimeSubsystem.generated.h"

class UWorldTimeSaveGame;

/**
 * 世界命名空间共享的服务器权威时间。
 * 客户端从 RobotGameState 的复制快照读取并使用服务器世界时间外推，不在本地自行 Tick。
 */
UCLASS(Config=Game, DefaultConfig)
class ROBOT_API UTimeSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

	bool bIsTicking = false;
	bool bWorldSaveReady = false;
	bool bWorldLoadInProgress = false;
	bool bAutoSaveInFlight = false;
	double LastUpdatePlatformSeconds = 0.0;
	double LastAutoSavePlatformSeconds = 0.0;
	double NextAutoSaveAttemptPlatformSeconds = 0.0;
	UPROPERTY(Transient)
	double TotalTime = 0.0;
	double RuntimeGameDaySeconds = 600.0;
	float RuntimeDayStartHour = 6.0f;
	float RuntimeNightStartHour = 18.0f;
	TArray<FSeasonWeatherConfig> RuntimeSeasons;
	int64 RuntimeSeasonCycleDays = 0;
	int64 WeatherDayNumber = 0;
	FName CurrentWeatherId = NAME_None;
	FName NextWeatherId = NAME_None;
	int32 WeatherSeed = 0;
	FWorldCalendarSnapshot CalendarSnapshot;
	uint64 CalendarStateRevision = 0;
	FTimerHandle TimerHandle;
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;

	UPROPERTY(Config, EditAnywhere, Category="Time", meta=(ClampMin="0.05"))
	float TickIntervalSeconds = 1.0f;
	UPROPERTY(Config, EditAnywhere, Category="Time")
	bool bAutoStartOnServer = true;
	UPROPERTY(Config, EditAnywhere, Category="Time|Save", meta=(ClampMin="5.0", ClampMax="3600.0"))
	float AutoSaveIntervalSeconds = 60.0f;
	UPROPERTY(Config, EditAnywhere, Category="Time|Save", meta=(ClampMin="1.0", ClampMax="300.0"))
	float AutoSaveRetryDelaySeconds = 10.0f;

	void BindServer(FSubsystemCollectionBase& Collection);
	void PublishTimeSnapshot(bool bForceNetUpdate = false) const;
	void CompletePendingLoads(bool bSucceeded);
	void AutoSaveWorldTime();
	void LoadCalendarConfig();
	int64 GetDayNumberAtTime(double InTotalTime) const;
	bool ResolveSeasonForDay(int64 DayNumber, int32& OutSeasonIndex, int32& OutDayInSeason,
		const FSeasonWeatherConfig*& OutSeason) const;
	FName GenerateWeatherForDay(int64 DayNumber) const;
	bool IsWeatherValidForDay(FName WeatherId, int64 DayNumber) const;
	bool RefreshCalendarState(bool bForceReset = false);
	void WriteStateToSaveGame(UWorldTimeSaveGame* SaveGame) const;
	FWorldCalendarSnapshot BuildCalendarSnapshot(int64 DayNumber) const;
	static bool IsHourInDaylight(float Hour, float DayStartHour, float NightStartHour);

	UFUNCTION()
	void Server_UpdateTime();

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerAutoSave(const FUniqueNetIdRepl& UserId);
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) override;

protected:
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="World Time")
	void Server_SetTime(double TimeSeconds);
	/**
	 * 
	 * @param OutDay 第几天（从1计数）
	 * @param bOutIsDay 是否是白天
	 * @param OutTimeInSegment 当天已经过去的秒数
	 * @param OutDaySeconds 一天的秒数
	 * @return 
	 */
	UFUNCTION(BlueprintCallable, Category="World Time")
	void GetDayTime(int32& OutDay, bool& bOutIsDay, float& OutTimeInDay, float& OutDaySeconds) const;

	void Server_StartTick();
	void Server_StopTick();
	/** 服务端返回权威值；客户端返回由复制快照外推的同步值。 */
	UFUNCTION(BlueprintPure, Category="Time")
	double GetTotalTime() const;
	/** 查询或计算 GetGameDayRealMinutes。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	float GetGameDayRealMinutes() const;
	/** 查询或计算 GetDayProgress。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	float GetDayProgress() const;
	/** 查询或计算 GetTimeOfDayHours。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	float GetTimeOfDayHours() const;
	/** 查询或计算 IsDaytime。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	bool IsDaytime() const;
	/** 查询或计算 GetCalendarSnapshot。 */
	UFUNCTION(BlueprintPure, Category="World Time")
	FWorldCalendarSnapshot GetCalendarSnapshot() const;
	/** 查询或计算 GetCalendarSnapshot。 */
	UFUNCTION(BlueprintPure, Category="Weather")
	FName GetCurrentWeatherId() const { return GetCalendarSnapshot().CurrentWeatherId; }
	/** 查询或计算 GetCalendarSnapshot。 */
	UFUNCTION(BlueprintPure, Category="Weather")
	FName GetNextWeatherId() const { return GetCalendarSnapshot().NextWeatherId; }
};
