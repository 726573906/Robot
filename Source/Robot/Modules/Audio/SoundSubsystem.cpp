// Fill out your copyright notice in the Description page of Project Settings.


#include "SoundSubsystem.h"
#include "AudioModulationStatics.h"
#include "RobotAudioSettings.h"
#include "Components/AudioComponent.h"
#include "Robot/Modules/Settings/RobotGameUserSettings.h"
#include "Robot/Utility/AsyncLoad.h"

UAudioComponent* USoundSubsystem::GetAudioComponent()
{
	if (!IsValid(AudioComponent))
	{
		AudioComponent = NewObject<UAudioComponent>(this, UAudioComponent::StaticClass());
		AudioComponent->bIsUISound = true;
		AudioComponent->bAllowSpatialization = false;
		AudioComponent->bAutoActivate = false;
		AudioComponent->bAutoDestroy = false;
		AudioComponent->bIgnoreForFlushing = false;
		AudioComponent->AudioDeviceID = INDEX_NONE;
		if (UWorld* World = GetWorld())
		{
			AudioComponent->RegisterComponentWithWorld(World);
			AudioComponent->SoundClassOverride = GetSoundClass(ERobotAudioType::Music);
		}
		AudioComponent->SetVolumeMultiplier(1);
		AudioComponent->SetPitchMultiplier(1);
	}

	return AudioComponent;
}

bool USoundSubsystem::GetSoundConfig(FName Id, FSoundConfig& Config)
{
	if (Id.IsNone() || !IsValid(SoundTable))
	{
		return false;
	}
	if (const FSoundConfig* Cfg = SoundTable->FindRow<FSoundConfig>(Id, "GetSoundConfig"))
	{
		Config = *Cfg;
		return true;
	}
	return false;
}

void USoundSubsystem::DelayPlay(USoundBase* NewSoundWave)
{
	UWorld* World = GetWorld();
	if (!World || !IsValid(NewSoundWave) || WillPlaySoundWave == NewSoundWave)
	{
		return;
	}
	WillPlaySoundWave = NewSoundWave;
	if (NewSoundWave == BackgroundSoundWave) //正在FadeOut其他音乐，又切回了原音乐
	{
		PlayNew();
	}
	else
	{
		if (TimerHandle.IsValid())
		{
			World->GetTimerManager().ClearTimer(TimerHandle);
		}
		if (IsValid(AudioComponent))
		{
			AudioComponent->FadeOut(FadeTime, 0);
			OnBackgroundSoundPlayChange.Broadcast(false);
		}
		World->GetTimerManager().SetTimer(TimerHandle, this, &USoundSubsystem::PlayNew, FadeTime, false);
	}
}

void USoundSubsystem::PlayNew()
{
	if (UWorld* World = GetWorld(); World && TimerHandle.IsValid())
	{
		World->GetTimerManager().ClearTimer(TimerHandle);
	}

	if (IsValid(WillPlaySoundWave))
	{
		if (auto Audio = GetAudioComponent())
		{
			if (const auto SoundWave = Cast<USoundWave>(WillPlaySoundWave))
			{
				SoundWave->bLooping = true;
			}
			Audio->SetSound(WillPlaySoundWave);
			Audio->FadeIn(FadeTime, 1.0f);
		}
	}
	if (BackgroundSoundWave != WillPlaySoundWave)
	{
		BackgroundSoundWave = WillPlaySoundWave;
		OnBackgroundSoundPlayChange.Broadcast(true);
	}
	WillPlaySoundWave = nullptr;
}

void USoundSubsystem::SetTotalVolume(float Volume)
{
	TotalVolume = FMath::Clamp(Volume, 0.0f, 1.0f);
	if (!GetWorld() || !IsValid(DefaultBaseMix))
	{
		return;
	}
	for (const TPair<ERobotAudioType, USoundControlBus*>& Pair : SoundBusMap)
	{
		if (IsValid(Pair.Value))
		{
			UAudioModulationStatics::UpdateMixByFilter(GetWorld(), DefaultBaseMix, Pair.Value->GetName(), nullptr,
				nullptr, TotalVolume * GetVolumeByType(Pair.Key), -1);
		}
	}
}

void USoundSubsystem::SetVolumeByType(ERobotAudioType AudioType, float Volume)
{
	const float SafeVolume = FMath::Clamp(Volume, 0.0f, 1.0f);
	VolumeMap.Add(AudioType, SafeVolume);
	USoundControlBus* SoundBus = SoundBusMap.FindRef(AudioType);
	if (GetWorld() && IsValid(DefaultBaseMix) && IsValid(SoundBus))
	{
		UAudioModulationStatics::UpdateMixByFilter(GetWorld(), DefaultBaseMix, SoundBus->GetName(), nullptr,
			nullptr, TotalVolume * SafeVolume, -1);
	}
}

void USoundSubsystem::InitAudioSettings()
{
	if (const URobotAudioSettings* RobotAudioSettings = GetDefault<URobotAudioSettings>())
	{
		SoundClassMap.Reset();
		SoundBusMap.Reset();
		VolumeMap.Reset();
		DownMixMap.Reset();
		DefaultBaseMix = nullptr;
		SoundTable = Cast<UDataTable>(RobotAudioSettings->SoundConfigTable.TryLoad());
		if (UObject* ObjPath = RobotAudioSettings->DefaultControlBusMix.TryLoad())
		{
			if (USoundControlBusMix* SoundControlBusMix = Cast<USoundControlBusMix>(ObjPath))
			{
				DefaultBaseMix = SoundControlBusMix;
			}
			else
			{
				ensureMsgf(SoundControlBusMix, TEXT("Default Control Bus Mix reference missing from CatWorld Audio Settings."));
			}
		}

		for (auto& Pair : RobotAudioSettings->AudioConfigMap)
		{
			VolumeMap.Add(Pair.Key, 1.0f);
			if (UObject* ObjPath = Pair.Value.ControlBus.TryLoad())
			{
				if (USoundControlBus* SoundControlBus = Cast<USoundControlBus>(ObjPath))
				{
					SoundBusMap.Add(Pair.Key, SoundControlBus);
				}
				else
				{
					ensureMsgf(SoundControlBus, TEXT("SoundControlBus %s reference missing from CatWorld Audio Settings."), *StaticEnum<ERobotAudioType>()->GetNameStringByValue((int64)(Pair.Key)));
				}
			}
			if (UObject* ObjPath = Pair.Value.SoundClass.TryLoad())
			{
				if (USoundClass* SoundClass = Cast<USoundClass>(ObjPath))
				{
					SoundClassMap.Add(Pair.Key, SoundClass);
				}
				else
				{
					ensureMsgf(SoundClass, TEXT("SoundControlBus %s reference missing from CatWorld Audio Settings."), *StaticEnum<ERobotAudioType>()->GetNameStringByValue((int64)(Pair.Key)));
				}
			}
		}

		for (auto& Pair : RobotAudioSettings->AudioConfigMap)
		{
			USoundControlBus* SoundBus = SoundBusMap.FindRef(Pair.Key);
			if (!IsValid(SoundBus))
			{
				continue;
			}
			FSoundControlBusMixStage BusMixStage_Down = UAudioModulationStatics::CreateBusMixStage(GetWorld(), SoundBus, 0.f, 1.0f, 1.0f);
			TArray<FSoundControlBusMixStage> DownStages;
			DownStages.Add(BusMixStage_Down);
			FString Name = FString::Printf(TEXT("%s"), *StaticEnum<ERobotAudioType>()->GetNameStringByValue((int64)(Pair.Key)));
			DownMixMap.Add(Pair.Key, UAudioModulationStatics::CreateBusMix(GetWorld(), FName(Name), DownStages, false));
		}

		if (IsValid(DefaultBaseMix))
		{
			UAudioModulationStatics::ActivateBusMix(GetWorld(), DefaultBaseMix);
		}
		URobotGameUserSettings* RobotGameUserSettings = URobotGameUserSettings::GetRobotGameUserSettings();
		SetTotalVolume(RobotGameUserSettings->GetTotalVolume());
		for (auto& Pair : VolumeMap)
		{
			SetVolumeByType(Pair.Key, RobotGameUserSettings->GetVolumeByType(static_cast<int32>(Pair.Key)));
		}
	}
}

void USoundSubsystem::Clear()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(TimerHandle);
	}
	if (IsValid(AudioComponent))
	{
		AudioComponent->DestroyComponent();
	}
	AudioComponent = nullptr;
	WillPlaySoundWave = nullptr;
	BackgroundSoundWave = nullptr;
	CurrentMusicId = NAME_None;
	CurrentMusic = NAME_None;
}

void USoundSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void USoundSubsystem::Deinitialize()
{
	Super::Deinitialize();
	Clear();
}

void USoundSubsystem::PlayMusic(FName Id)
{
	FSoundConfig Config;
	if (GetSoundConfig(Id, Config) && !CurrentMusicId.IsEqual(Id) && Config.Music.IsValid())
	{
		CurrentMusicId = Id;
		const FString RequestedPath = Config.Music.ToString();
		CurrentMusic = FName(*RequestedPath);
		const TWeakObjectPtr<USoundSubsystem> WeakThis(this);
		UAsyncLoad::AsyncLoadAsset<USoundBase>(Config.Music, [WeakThis, RequestedPath](USoundBase* SoundBase)
		{
			if (USoundSubsystem* Subsystem = WeakThis.Get(); IsValid(SoundBase) && Subsystem
				&& RequestedPath.Equals(Subsystem->CurrentMusic.ToString(), ESearchCase::CaseSensitive))
			{
				Subsystem->DelayPlay(SoundBase);
			}
		});
	}
}

void USoundSubsystem::Stop()
{
	if (AudioComponent)
	{
		AudioComponent->Stop();
	}
}

void USoundSubsystem::Play()
{
	if (AudioComponent)
	{
		AudioComponent->Play();
	}
}

void USoundSubsystem::SetPaused(bool bPause)
{
	if (AudioComponent)
	{
		AudioComponent->SetPaused(bPause);
	}
}

void USoundSubsystem::SaveAudioConfig()
{
	URobotGameUserSettings* RobotGameUserSettings = URobotGameUserSettings::GetRobotGameUserSettings();
	RobotGameUserSettings->SetTotalVolume(TotalVolume);
	for (auto& Pair : VolumeMap)
	{
		RobotGameUserSettings->SetVolumeByType(static_cast<int32>(Pair.Key), Pair.Value);
	}
	RobotGameUserSettings->ApplyHardwareBenchmarkResults();
}

void USoundSubsystem::AddVolumeDown(ERobotAudioType AudioType, FGameplayTag Reason)
{
	if (!VolumeDownMap.Contains(AudioType))
	{
		VolumeDownMap.Add(AudioType);
	}
	int32 Before = VolumeDownMap[AudioType].Num();
	VolumeDownMap[AudioType].Add(Reason);
	int32 After = VolumeDownMap[AudioType].Num();
	if (Before == 0 && After > 0)
	{
		USoundControlBusMix* Mix = DownMixMap.FindRef(AudioType);
		if (Mix)
		{
			UAudioModulationStatics::ActivateBusMix(GetWorld(), Mix);
		}
		else
		{
			UE_LOG(LogTemp, Error, TEXT("AddVolumeDown--Mix %s is nullptr"), *StaticEnum<ERobotAudioType>()->GetNameStringByValue((int64)(AudioType)))
		}
	}
}

void USoundSubsystem::RemoveVolumeDown(ERobotAudioType AudioType, FGameplayTag Reason)
{
	if (!VolumeDownMap.Contains(AudioType))
	{
		return;
	}

	int32 Before = VolumeDownMap[AudioType].Num();
	VolumeDownMap[AudioType].Remove(Reason);
	int32 After = VolumeDownMap[AudioType].Num();
	if (Before > 0 && After == 0)
	{
		USoundControlBusMix* Mix = DownMixMap.FindRef(AudioType);
		if (Mix)
		{
			UAudioModulationStatics::DeactivateBusMix(GetWorld(), Mix);
		}
		else
		{
			UE_LOG(LogTemp, Error, TEXT("AddVolumeDown--Mix %s is nullptr"), *StaticEnum<ERobotAudioType>()->GetNameStringByValue((int64)(AudioType)))
		}
	}
}

void USoundSubsystem::PauseAllSceneSound(bool bPause, FGameplayTag Reason)
{
	for (auto& AudioType : SceneSounds)
	{
		if (bPause)
		{
			AddVolumeDown(AudioType, Reason);
		}
		else
		{
			RemoveVolumeDown(AudioType, Reason);
		}
	}
}
