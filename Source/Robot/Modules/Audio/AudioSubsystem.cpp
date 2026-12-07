// Fill out your copyright notice in the Description page of Project Settings.


#include "AudioSubsystem.h"

#include "SoundSubsystem.h"

void UAudioSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (const auto SoundSubsystem = InWorld.GetGameInstance()->GetSubsystem<USoundSubsystem>())
	{
		SoundSubsystem->InitAudioSettings();
	}
}
