
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "RobotAudioSettings.h"
#include "Cfgs/SoundConfig.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SoundControlBusMix.h"
#include "SoundSubsystem.generated.h"

enum class ERobotAudioType : uint8;
/**
 * 
 */
UCLASS()
class ROBOT_API USoundSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
	constexpr static float FadeTime = 3.0f;
	float TotalVolume = 1.0f;
	UPROPERTY(Transient)
	TMap<ERobotAudioType, USoundClass*> SoundClassMap;
	TMap<ERobotAudioType, float> VolumeMap;
	UPROPERTY(Transient)
	TMap<ERobotAudioType, USoundControlBus*> SoundBusMap;
	UPROPERTY(Transient)
	TObjectPtr<USoundControlBusMix> DefaultBaseMix = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UDataTable> SoundTable;
	UPROPERTY(Transient)
	FName CurrentMusicId;
	UPROPERTY(Transient)
	FName CurrentMusic = "";
	UPROPERTY(Transient)
	USoundBase* BackgroundSoundWave;
	UPROPERTY(Transient)
	USoundBase* WillPlaySoundWave;
	FTimerHandle TimerHandle;

	UAudioComponent* GetAudioComponent();

	UPROPERTY(Transient)
	UAudioComponent* AudioComponent;

	bool GetSoundConfig(FName Id, FSoundConfig& Config);
	void DelayPlay(USoundBase* NewSoundWave);
	void PlayNew();

	USoundClass* GetSoundClass(ERobotAudioType AudioType)
	{
		return SoundClassMap.FindRef(AudioType);
	}

	float GetVolumeByType(ERobotAudioType AudioType) const
	{
		if (const auto Volume = VolumeMap.Find(AudioType))
		{
			return *Volume;
		}
		UE_LOG(LogTemp, Warning, TEXT("GetVolumeByType: %d not found"), AudioType);
		return 1.0f;
	}

	/**
	 * 设置总音量
	 * @param Volume 0-1
	 */
	UFUNCTION(BlueprintCallable)
	void SetTotalVolume(float Volume);
	/** 查询或计算 GetTotalVolume。 */
	UFUNCTION(BlueprintCallable)
	float GetTotalVolume() const
	{
		return TotalVolume;
	}

	/**
	 * 设置音量
	 * @param AudioType 通道类型
	 * @param Volume 0-1
	 */
	UFUNCTION(BlueprintCallable)
	void SetVolumeByType(ERobotAudioType AudioType, float Volume);

	void Clear();

public:
	void InitAudioSettings();
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBackgroundSoundPlayChange, bool, Play);

	/** OnBackgroundSoundPlayChange 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnBackgroundSoundPlayChange OnBackgroundSoundPlayChange;

	/** 执行 PlayMusic。 */
	UFUNCTION(BlueprintCallable)
	void PlayMusic(FName Id);
	/** 执行 Stop。 */
	UFUNCTION(BlueprintCallable)
	void Stop();

	/** 执行 Play。 */
	UFUNCTION(BlueprintCallable)
	void Play();

	/** 设置 SetPaused。 */
	UFUNCTION(BlueprintCallable)
	void SetPaused(bool bPause);
	/**
     * 保存设置
     */
	UFUNCTION(BlueprintCallable)
	void SaveAudioConfig();

	UPROPERTY(Transient)
	TMap<ERobotAudioType, USoundControlBusMix*> DownMixMap;
	TMap<ERobotAudioType, TSet<FGameplayTag>> VolumeDownMap;
	void AddVolumeDown(ERobotAudioType AudioType, FGameplayTag Reason);
	void RemoveVolumeDown(ERobotAudioType AudioType, FGameplayTag Reason);

	TArray<ERobotAudioType> SceneSounds = {
		ERobotAudioType::Music,
		ERobotAudioType::Master,
		ERobotAudioType::Dialogue
	};
	/** 执行 PauseAllSceneSound。 */
	UFUNCTION(BlueprintCallable)
	void PauseAllSceneSound(bool bPause, FGameplayTag Reason);
};
