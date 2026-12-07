// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotGameUserSettings.h"

URobotGameUserSettings* URobotGameUserSettings::GetRobotGameUserSettings()
{
	return Cast<URobotGameUserSettings>(GEngine->GetGameUserSettings());
}

void URobotGameUserSettings::SetTotalVolume(float Volume)
{
	TotalVolume = Volume;
}

float URobotGameUserSettings::GetTotalVolume()
{
	return TotalVolume;
}

float URobotGameUserSettings::GetVolumeByType(int32 AudioType)
{
	return VolumeMap.FindOrAdd(AudioType, 1.f);
}

void URobotGameUserSettings::SetVolumeByType(int32 AudioType, float Volume)
{
	VolumeMap.Add(AudioType, Volume);
}
