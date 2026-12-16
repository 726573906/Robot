// Fill out your copyright notice in the Description page of Project Settings.


#include "TimeSubsystem.h"

#include "WorldTimeSaveGame.h"
#include "WorldTimeSettings.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Robot/Core/GameMode/RobotGameState.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "TimerManager.h"

namespace
{
	const FName WorldTimeSaveParticipant(TEXT("WorldTime"));
}

void UTimeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LoadCalendarConfig();
	// 与其他存档参与者一样在所有运行模式注册；客户端不会触发服务器生命周期委托。
	// 不依赖 Initialize 阶段 GetWorld() 是否已经可用，避免初始化时序导致漏注册。
	BindServer(Collection);
}

void UTimeSubsystem::Deinitialize()
{
	Server_StopTick();
	PendingLoadPlayers.Empty();
	bWorldLoadInProgress = false;
	bWorldSaveReady = false;
	bAutoSaveInFlight = false;
	Super::Deinitialize();
}

void UTimeSubsystem::Server_SetTime(const double TimeSeconds)
{
	if (GetWorld() && GetWorld()->GetNetMode() != NM_Client && FMath::IsFinite(TimeSeconds))
	{
		TotalTime = FMath::Max(0.0, TimeSeconds);
		LastUpdatePlatformSeconds = FPlatformTime::Seconds();
		RefreshCalendarState();
		PublishTimeSnapshot(true);
		NextAutoSaveAttemptPlatformSeconds = 0.0;
		if (bWorldSaveReady && !bAutoSaveInFlight)
		{
			AutoSaveWorldTime();
		}
	}
}

void UTimeSubsystem::GetDayTime(int32& OutDay, bool& bOutIsDay, float& OutTimeInDay,
	float& OutDaySeconds) const
{
	const FWorldCalendarSnapshot Snapshot = GetCalendarSnapshot();
	const double SafeDaySeconds = FMath::Max(1.0,
		static_cast<double>(Snapshot.RealMinutesPerGameDay) * 60.0);
	const double SynchronizedTime = FMath::Max(0.0, GetTotalTime());
	const double FullDaysValue = SynchronizedTime / SafeDaySeconds;
	const int64 FullDays = FullDaysValue >= static_cast<double>(MAX_int64)
		? MAX_int64 : FMath::FloorToInt64(FullDaysValue);
	OutDay = FullDays >= MAX_int32 - 1 ? MAX_int32 : static_cast<int32>(FullDays + 1); // 从1计数
	const double TimeInDay = FMath::Fmod(SynchronizedTime, SafeDaySeconds);
	const float Hour = static_cast<float>((TimeInDay / SafeDaySeconds) * 24.0);
	bOutIsDay = IsHourInDaylight(Hour, Snapshot.DayStartHour, Snapshot.NightStartHour);
	OutTimeInDay = static_cast<float>(TimeInDay);
	OutDaySeconds = static_cast<float>(SafeDaySeconds);
}


void UTimeSubsystem::Server_StartTick()
{
	if (!bIsTicking && GetWorld() && GetWorld()->GetNetMode() != NM_Client)
	{
		bIsTicking = true;
		LastUpdatePlatformSeconds = FPlatformTime::Seconds();
		const float SafeTickInterval = FMath::Max(0.05f, TickIntervalSeconds);
		GetWorld()->GetTimerManager().SetTimer(TimerHandle, this,
			&UTimeSubsystem::Server_UpdateTime, SafeTickInterval, true);
		RefreshCalendarState();
		PublishTimeSnapshot(true);
	}
}

void UTimeSubsystem::Server_UpdateTime()
{
	if (!bIsTicking || !GetWorld() || GetWorld()->GetNetMode() == NM_Client)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const double DeltaSeconds = LastUpdatePlatformSeconds > 0.0
		? FMath::Max(0.0, Now - LastUpdatePlatformSeconds)
		: FMath::Max(0.05, static_cast<double>(TickIntervalSeconds));
	LastUpdatePlatformSeconds = Now;
	TotalTime += DeltaSeconds;
	if (RefreshCalendarState())
	{
		// 跨天后立即安排一次世界时间存档，确保当前天气和次日预报尽快落盘。
		NextAutoSaveAttemptPlatformSeconds = 0.0;
	}
	PublishTimeSnapshot(true);
	if (bWorldSaveReady && !bAutoSaveInFlight
		&& (NextAutoSaveAttemptPlatformSeconds <= 0.0 || Now >= NextAutoSaveAttemptPlatformSeconds))
	{
		AutoSaveWorldTime();
	}
}

void UTimeSubsystem::Server_StopTick()
{
	if (bIsTicking)
	{
		const double Now = FPlatformTime::Seconds();
		if (LastUpdatePlatformSeconds > 0.0)
		{
			TotalTime += FMath::Max(0.0, Now - LastUpdatePlatformSeconds);
		}
		if (GetWorld())
		{
			GetWorld()->GetTimerManager().ClearTimer(TimerHandle);
		}
		bIsTicking = false;
		LastUpdatePlatformSeconds = 0.0;
		RefreshCalendarState();
		PublishTimeSnapshot(true);
	}
}

double UTimeSubsystem::GetTotalTime() const
{
	if (const UWorld* World = GetWorld(); World && World->GetNetMode() == NM_Client)
	{
		if (const ARobotGameState* GameState = World->GetGameState<ARobotGameState>())
		{
			return GameState->GetSynchronizedWorldTimeSeconds();
		}
	}
	double Result = TotalTime;
	if (bIsTicking && LastUpdatePlatformSeconds > 0.0)
	{
		Result += FMath::Max(0.0, FPlatformTime::Seconds() - LastUpdatePlatformSeconds);
	}
	return Result;
}

void UTimeSubsystem::LoadCalendarConfig()
{
	RuntimeSeasons.Reset();
	RuntimeSeasonCycleDays = 0;
	const UWorldTimeSettings* Settings = UWorldTimeSettings::Get();
	const float ConfiguredMinutes = Settings && FMath::IsFinite(Settings->RealMinutesPerGameDay)
		? Settings->RealMinutesPerGameDay : 10.0f;
	RuntimeGameDaySeconds = FMath::Max(0.1, static_cast<double>(ConfiguredMinutes)) * 60.0;

	const auto NormalizeHour = [](const float Hour)
	{
		if (!FMath::IsFinite(Hour))
		{
			return 0.0f;
		}
		float Result = FMath::Fmod(Hour, 24.0f);
		if (Result < 0.0f)
		{
			Result += 24.0f;
		}
		return Result;
	};
	RuntimeDayStartHour = NormalizeHour(Settings ? Settings->DayStartHour : 6.0f);
	RuntimeNightStartHour = NormalizeHour(Settings ? Settings->NightStartHour : 18.0f);
	if (FMath::IsNearlyEqual(RuntimeDayStartHour, RuntimeNightStartHour))
	{
		UE_LOG(LogTemp, Error, TEXT("昼夜配置的 DayStartHour 与 NightStartHour 不能相同，已使用 6/18 点。"));
		RuntimeDayStartHour = 6.0f;
		RuntimeNightStartHour = 18.0f;
	}

	TSet<FName> UsedSeasonIds;
	if (Settings)
	{
		for (const FSeasonWeatherConfig& ConfiguredSeason : Settings->Seasons)
		{
			if (ConfiguredSeason.SeasonId.IsNone() || ConfiguredSeason.DurationDays <= 0
				|| UsedSeasonIds.Contains(ConfiguredSeason.SeasonId))
			{
				UE_LOG(LogTemp, Error, TEXT("忽略无效或重复的季节配置：SeasonId=%s DurationDays=%d"),
					*ConfiguredSeason.SeasonId.ToString(), ConfiguredSeason.DurationDays);
				continue;
			}

			FSeasonWeatherConfig RuntimeSeason;
			RuntimeSeason.SeasonId = ConfiguredSeason.SeasonId;
			RuntimeSeason.DurationDays = ConfiguredSeason.DurationDays;
			TSet<FName> UsedWeatherIds;
			for (const FWeatherProbabilityConfig& Weather : ConfiguredSeason.WeatherProbabilities)
			{
				if (Weather.WeatherId.IsNone() || !FMath::IsFinite(Weather.ProbabilityWeight)
					|| Weather.ProbabilityWeight <= 0.0f || UsedWeatherIds.Contains(Weather.WeatherId))
				{
					UE_LOG(LogTemp, Error,
						TEXT("忽略季节中的无效或重复天气：SeasonId=%s WeatherId=%s Weight=%f"),
						*ConfiguredSeason.SeasonId.ToString(), *Weather.WeatherId.ToString(),
						Weather.ProbabilityWeight);
					continue;
				}
				RuntimeSeason.WeatherProbabilities.Add(Weather);
				UsedWeatherIds.Add(Weather.WeatherId);
			}
			if (RuntimeSeason.WeatherProbabilities.IsEmpty())
			{
				UE_LOG(LogTemp, Error, TEXT("季节没有有效天气，已忽略：SeasonId=%s"),
					*ConfiguredSeason.SeasonId.ToString());
				continue;
			}
			if (RuntimeSeasonCycleDays > MAX_int64 - RuntimeSeason.DurationDays)
			{
				UE_LOG(LogTemp, Error, TEXT("季节总天数溢出，后续季节已忽略。"));
				break;
			}
			RuntimeSeasonCycleDays += RuntimeSeason.DurationDays;
			RuntimeSeasons.Add(MoveTemp(RuntimeSeason));
			UsedSeasonIds.Add(ConfiguredSeason.SeasonId);
		}
	}

	if (RuntimeSeasons.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("没有有效的季节天气配置，已使用 DefaultSeason/Clear 安全配置。"));
		FSeasonWeatherConfig& FallbackSeason = RuntimeSeasons.AddDefaulted_GetRef();
		FallbackSeason.SeasonId = TEXT("DefaultSeason");
		FallbackSeason.DurationDays = 30;
		FWeatherProbabilityConfig& FallbackWeather = FallbackSeason.WeatherProbabilities.AddDefaulted_GetRef();
		FallbackWeather.WeatherId = TEXT("Clear");
		FallbackWeather.ProbabilityWeight = 1.0f;
		RuntimeSeasonCycleDays = FallbackSeason.DurationDays;
	}
	CalendarSnapshot = BuildCalendarSnapshot(1);
}

int64 UTimeSubsystem::GetDayNumberAtTime(const double InTotalTime) const
{
	const double SafeTime = FMath::IsFinite(InTotalTime) ? FMath::Max(0.0, InTotalTime) : 0.0;
	const double SafeDaySeconds = FMath::Max(1.0, RuntimeGameDaySeconds);
	const double FullDays = SafeTime / SafeDaySeconds;
	return FullDays >= static_cast<double>(MAX_int64 - 1)
		? MAX_int64 : FMath::FloorToInt64(FullDays) + 1;
}

bool UTimeSubsystem::ResolveSeasonForDay(const int64 DayNumber, int32& OutSeasonIndex,
	int32& OutDayInSeason, const FSeasonWeatherConfig*& OutSeason) const
{
	OutSeasonIndex = INDEX_NONE;
	OutDayInSeason = 0;
	OutSeason = nullptr;
	if (DayNumber < 1 || RuntimeSeasons.IsEmpty() || RuntimeSeasonCycleDays <= 0)
	{
		return false;
	}
	int64 DayInCycle = (DayNumber - 1) % RuntimeSeasonCycleDays;
	for (int32 Index = 0; Index < RuntimeSeasons.Num(); ++Index)
	{
		const FSeasonWeatherConfig& Season = RuntimeSeasons[Index];
		if (DayInCycle < Season.DurationDays)
		{
			OutSeasonIndex = Index;
			OutDayInSeason = static_cast<int32>(DayInCycle) + 1;
			OutSeason = &Season;
			return true;
		}
		DayInCycle -= Season.DurationDays;
	}
	return false;
}

FName UTimeSubsystem::GenerateWeatherForDay(const int64 DayNumber) const
{
	int32 SeasonIndex = INDEX_NONE;
	int32 DayInSeason = 0;
	const FSeasonWeatherConfig* Season = nullptr;
	if (!ResolveSeasonForDay(DayNumber, SeasonIndex, DayInSeason, Season) || !Season)
	{
		return NAME_None;
	}
	double TotalWeight = 0.0;
	for (const FWeatherProbabilityConfig& Weather : Season->WeatherProbabilities)
	{
		TotalWeight += static_cast<double>(Weather.ProbabilityWeight);
	}
	if (!FMath::IsFinite(TotalWeight) || TotalWeight <= 0.0)
	{
		return NAME_None;
	}
	uint32 MixedSeed = HashCombine(GetTypeHash(WeatherSeed), GetTypeHash(DayNumber));
	MixedSeed = HashCombine(MixedSeed, GetTypeHash(Season->SeasonId));
	if (MixedSeed == 0)
	{
		MixedSeed = 1;
	}
	FRandomStream Random(static_cast<int32>(MixedSeed));
	const double Selection = static_cast<double>(Random.GetFraction()) * TotalWeight;
	double Accumulated = 0.0;
	for (const FWeatherProbabilityConfig& Weather : Season->WeatherProbabilities)
	{
		Accumulated += static_cast<double>(Weather.ProbabilityWeight);
		if (Selection < Accumulated)
		{
			return Weather.WeatherId;
		}
	}
	return Season->WeatherProbabilities.Last().WeatherId;
}

bool UTimeSubsystem::IsWeatherValidForDay(const FName WeatherId, const int64 DayNumber) const
{
	int32 SeasonIndex = INDEX_NONE;
	int32 DayInSeason = 0;
	const FSeasonWeatherConfig* Season = nullptr;
	if (WeatherId.IsNone() || !ResolveSeasonForDay(DayNumber, SeasonIndex, DayInSeason, Season) || !Season)
	{
		return false;
	}
	return Season->WeatherProbabilities.ContainsByPredicate([WeatherId](const FWeatherProbabilityConfig& Weather)
	{
		return Weather.WeatherId == WeatherId && Weather.ProbabilityWeight > 0.0f;
	});
}

bool UTimeSubsystem::RefreshCalendarState(const bool bForceReset)
{
	const int64 CurrentDay = GetDayNumberAtTime(GetTotalTime());
	bool bChanged = false;
	if (WeatherSeed == 0)
	{
		WeatherSeed = static_cast<int32>(FGuid::NewGuid().A);
		if (WeatherSeed == 0)
		{
			WeatherSeed = 1;
		}
		bChanged = true;
	}

	if (bForceReset || WeatherDayNumber <= 0 || CurrentDay < WeatherDayNumber)
	{
		WeatherDayNumber = CurrentDay;
		CurrentWeatherId = GenerateWeatherForDay(CurrentDay);
		NextWeatherId = GenerateWeatherForDay(CurrentDay == MAX_int64 ? CurrentDay : CurrentDay + 1);
		bChanged = true;
	}
	else if (CurrentDay > WeatherDayNumber)
	{
		const bool bIsFollowingForecast = CurrentDay == WeatherDayNumber + 1
			&& IsWeatherValidForDay(NextWeatherId, CurrentDay);
		CurrentWeatherId = bIsFollowingForecast ? NextWeatherId : GenerateWeatherForDay(CurrentDay);
		WeatherDayNumber = CurrentDay;
		NextWeatherId = GenerateWeatherForDay(CurrentDay == MAX_int64 ? CurrentDay : CurrentDay + 1);
		bChanged = true;
	}

	if (!IsWeatherValidForDay(CurrentWeatherId, CurrentDay))
	{
		CurrentWeatherId = GenerateWeatherForDay(CurrentDay);
		bChanged = true;
	}
	const int64 NextDay = CurrentDay == MAX_int64 ? CurrentDay : CurrentDay + 1;
	if (!IsWeatherValidForDay(NextWeatherId, NextDay))
	{
		NextWeatherId = GenerateWeatherForDay(NextDay);
		bChanged = true;
	}

	const FWorldCalendarSnapshot NewSnapshot = BuildCalendarSnapshot(CurrentDay);
	if (!CalendarSnapshot.Equals(NewSnapshot))
	{
		CalendarSnapshot = NewSnapshot;
		bChanged = true;
	}
	if (bChanged)
	{
		++CalendarStateRevision;
	}
	return bChanged;
}

FWorldCalendarSnapshot UTimeSubsystem::BuildCalendarSnapshot(const int64 DayNumber) const
{
	FWorldCalendarSnapshot Snapshot;
	Snapshot.DayNumber = FMath::Max<int64>(1, DayNumber);
	Snapshot.CurrentWeatherId = CurrentWeatherId;
	Snapshot.NextWeatherId = NextWeatherId;
	Snapshot.RealMinutesPerGameDay = static_cast<float>(RuntimeGameDaySeconds / 60.0);
	Snapshot.DayStartHour = RuntimeDayStartHour;
	Snapshot.NightStartHour = RuntimeNightStartHour;

	int32 SeasonIndex = INDEX_NONE;
	int32 DayInSeason = 0;
	const FSeasonWeatherConfig* Season = nullptr;
	if (ResolveSeasonForDay(Snapshot.DayNumber, SeasonIndex, DayInSeason, Season) && Season)
	{
		Snapshot.SeasonNumber = SeasonIndex + 1;
		Snapshot.SeasonId = Season->SeasonId;
		Snapshot.DayInSeason = DayInSeason;
		Snapshot.SeasonDurationDays = Season->DurationDays;
	}
	const int64 NextDay = Snapshot.DayNumber == MAX_int64 ? Snapshot.DayNumber : Snapshot.DayNumber + 1;
	if (ResolveSeasonForDay(NextDay, SeasonIndex, DayInSeason, Season) && Season)
	{
		Snapshot.NextDaySeasonId = Season->SeasonId;
	}
	return Snapshot;
}

void UTimeSubsystem::WriteStateToSaveGame(UWorldTimeSaveGame* SaveGame) const
{
	if (!SaveGame)
	{
		return;
	}
	SaveGame->TotalTimeSeconds = FMath::Max(0.0, GetTotalTime());
	SaveGame->WeatherDayNumber = WeatherDayNumber;
	SaveGame->CurrentWeatherId = CurrentWeatherId;
	SaveGame->NextWeatherId = NextWeatherId;
	SaveGame->WeatherSeed = WeatherSeed;
}

bool UTimeSubsystem::IsHourInDaylight(const float Hour, const float DayStartHour, const float NightStartHour)
{
	if (DayStartHour < NightStartHour)
	{
		return Hour >= DayStartHour && Hour < NightStartHour;
	}
	return Hour >= DayStartHour || Hour < NightStartHour;
}

float UTimeSubsystem::GetGameDayRealMinutes() const
{
	return FMath::Max(0.1f, GetCalendarSnapshot().RealMinutesPerGameDay);
}

float UTimeSubsystem::GetDayProgress() const
{
	const double DaySeconds = FMath::Max(1.0, static_cast<double>(GetGameDayRealMinutes()) * 60.0);
	return static_cast<float>(FMath::Fmod(FMath::Max(0.0, GetTotalTime()), DaySeconds) / DaySeconds);
}

float UTimeSubsystem::GetTimeOfDayHours() const
{
	return GetDayProgress() * 24.0f;
}

bool UTimeSubsystem::IsDaytime() const
{
	const FWorldCalendarSnapshot Snapshot = GetCalendarSnapshot();
	return IsHourInDaylight(GetTimeOfDayHours(), Snapshot.DayStartHour, Snapshot.NightStartHour);
}

FWorldCalendarSnapshot UTimeSubsystem::GetCalendarSnapshot() const
{
	if (const UWorld* World = GetWorld(); World && World->GetNetMode() == NM_Client)
	{
		if (const ARobotGameState* GameState = World->GetGameState<ARobotGameState>())
		{
			if (GameState->IsWorldTimeInitialized())
			{
				return GameState->GetWorldCalendarSnapshot();
			}
		}
	}
	return CalendarSnapshot;
}

void UTimeSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	Collection.InitializeDependency<UWorldContextSubsystem>();
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(WorldTimeSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UTimeSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UTimeSubsystem::OnServerQuitGame);
}

FString UTimeSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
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

ERobotSaveScope UTimeSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString UTimeSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_WorldTime);
}

TSubclassOf<UBaseSaveGame> UTimeSubsystem::GetSaveGameClass()
{
	return UWorldTimeSaveGame::StaticClass();
}

void UTimeSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	if (const UWorldTimeSaveGame* SaveGame = GetSaveGame<UWorldTimeSaveGame>(UserId))
	{
		TotalTime = FMath::Max(0.0, SaveGame->TotalTimeSeconds);
		WeatherDayNumber = SaveGame->WeatherDayNumber;
		CurrentWeatherId = SaveGame->CurrentWeatherId;
		NextWeatherId = SaveGame->NextWeatherId;
		WeatherSeed = SaveGame->WeatherSeed;
		RefreshCalendarState();
	}
}

void UTimeSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid())
	{
		return;
	}
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		CompletePendingLoads(true);
		return;
	}
	if (bWorldLoadInProgress)
	{
		return;
	}

	bWorldLoadInProgress = true;
	const FUniqueNetIdRepl WorldSaveId;
	Server_LoadSaveGame(WorldSaveId, [this, WorldSaveId](const bool bSucceeded, UBaseSaveGame* InSaveGame)
	{
		bWorldLoadInProgress = false;
		if (!bSucceeded || !Cast<UWorldTimeSaveGame>(InSaveGame))
		{
			if (!GetSaveGame<UWorldTimeSaveGame>(WorldSaveId))
			{
				InitSaveGame(WorldSaveId);
			}
		}
		bWorldSaveReady = GetSaveGame<UWorldTimeSaveGame>(WorldSaveId) != nullptr;
		if (bWorldSaveReady)
		{
			Init(WorldSaveId);
			LastAutoSavePlatformSeconds = FPlatformTime::Seconds();
			// 启动后尽快保存旧存档升级出的天气种子、当天天气和次日预报。
			NextAutoSaveAttemptPlatformSeconds = 0.0;
			if (bAutoStartOnServer)
			{
				Server_StartTick();
			}
			else
			{
				PublishTimeSnapshot(true);
				AutoSaveWorldTime();
			}
		}
		CompletePendingLoads(bWorldSaveReady);
	});
}

void UTimeSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldSaveId;
	UWorldTimeSaveGame* SaveGame = GetSaveGame<UWorldTimeSaveGame>(WorldSaveId);
	if (!bWorldSaveReady || !SaveGame)
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, WorldTimeSaveParticipant, false);
		}
		return;
	}
	// GetTotalTime 会补上最后一次定时器回调后的单调时间差，但不会修改共享 TotalTime，
	// 因此多个玩家同帧退出也不会重复累计。
	RefreshCalendarState();
	WriteStateToSaveGame(SaveGame);
	const TWeakObjectPtr<UTimeSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame, [WeakThis, UserId](const bool bSucceeded)
	{
		if (UTimeSubsystem* Subsystem = WeakThis.Get())
		{
			if (bSucceeded)
			{
				Subsystem->LastAutoSavePlatformSeconds = FPlatformTime::Seconds();
				Subsystem->NextAutoSaveAttemptPlatformSeconds = Subsystem->LastAutoSavePlatformSeconds
					+ FMath::Max(5.0, static_cast<double>(Subsystem->AutoSaveIntervalSeconds));
			}
			if (UServerSubsystem* ServerSubsystem = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
			{
				ServerSubsystem->CompletePlayerSave(UserId, WorldTimeSaveParticipant, bSucceeded);
			}
		}
	});
}

void UTimeSubsystem::AutoSaveWorldTime()
{
	const FUniqueNetIdRepl WorldSaveId;
	UWorldTimeSaveGame* SaveGame = GetSaveGame<UWorldTimeSaveGame>(WorldSaveId);
	if (!bWorldSaveReady || !SaveGame || bAutoSaveInFlight)
	{
		return;
	}
	bAutoSaveInFlight = true;
	NextAutoSaveAttemptPlatformSeconds = FPlatformTime::Seconds()
		+ FMath::Max(1.0, static_cast<double>(AutoSaveRetryDelaySeconds));
	RefreshCalendarState();
	const uint64 SavedCalendarRevision = CalendarStateRevision;
	WriteStateToSaveGame(SaveGame);
	const TWeakObjectPtr<UTimeSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame, [WeakThis, SavedCalendarRevision](const bool bSucceeded)
	{
		if (UTimeSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->bAutoSaveInFlight = false;
			if (bSucceeded)
			{
				Subsystem->LastAutoSavePlatformSeconds = FPlatformTime::Seconds();
				if (Subsystem->CalendarStateRevision != SavedCalendarRevision)
				{
					Subsystem->NextAutoSaveAttemptPlatformSeconds = 0.0;
					Subsystem->AutoSaveWorldTime();
				}
				else
				{
					Subsystem->NextAutoSaveAttemptPlatformSeconds = Subsystem->LastAutoSavePlatformSeconds
						+ FMath::Max(5.0, static_cast<double>(Subsystem->AutoSaveIntervalSeconds));
				}
			}
			else
			{
				Subsystem->NextAutoSaveAttemptPlatformSeconds = FPlatformTime::Seconds()
					+ FMath::Max(1.0, static_cast<double>(Subsystem->AutoSaveRetryDelaySeconds));
			}
		}
	});
}

void UTimeSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const TMap<FString, FUniqueNetIdRepl> Players = MoveTemp(PendingLoadPlayers);
	PendingLoadPlayers.Empty();
	if (!ServerSubsystem)
	{
		return;
	}
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		ServerSubsystem->CompletePlayerLoad(Pair.Value, WorldTimeSaveParticipant, bSucceeded);
	}
}

void UTimeSubsystem::PublishTimeSnapshot(const bool bForceNetUpdate) const
{
	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_Client)
	{
		return;
	}
	if (ARobotGameState* GameState = World->GetGameState<ARobotGameState>())
	{
		GameState->Server_SetWorldTimeSnapshot(GetTotalTime(), bIsTicking, bWorldSaveReady,
			CalendarSnapshot, bForceNetUpdate);
	}
}
