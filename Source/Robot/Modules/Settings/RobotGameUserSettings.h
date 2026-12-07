
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameUserSettings.h"
#include "RobotGameUserSettings.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API URobotGameUserSettings : public UGameUserSettings
{
	GENERATED_BODY()

protected:
	UPROPERTY(config)
	float TotalVolume = 1.0f;

	UPROPERTY(Config)
	TMap<int32, float> VolumeMap;

public:
	static URobotGameUserSettings* GetRobotGameUserSettings();
	/** 设置 SetTotalVolume。 */
	UFUNCTION(BlueprintCallable, Category=Settings)
	void SetTotalVolume(float Volume);
	/** 查询或计算 GetTotalVolume。 */
	UFUNCTION(BlueprintCallable, Category=Settings)
	float GetTotalVolume();
	/** 查询或计算 GetVolumeByType。 */
	UFUNCTION(BlueprintCallable, Category=Settings)
	float GetVolumeByType(int32 AudioType);
	/** 设置 SetVolumeByType。 */
	UFUNCTION(BlueprintCallable, Category=Settings)
	void SetVolumeByType(int32 AudioType, float Volume);
};
