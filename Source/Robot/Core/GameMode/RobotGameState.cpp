// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotGameState.h"

#include "Net/UnrealNetwork.h"
#include "Robot/Modules/CharacterProfile/CharacterProfileSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/World/WorldSessionSubsystem.h"

ARobotGameState::ARobotGameState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	ServerFPS = 0.0f;
}

void ARobotGameState::PreInitializeComponents()
{
	Super::PreInitializeComponents();
	Init();
}

void ARobotGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME(ThisClass, ServerFPS);
	DOREPLIFETIME(ThisClass, WorldTimeSnapshotSeconds);
	DOREPLIFETIME(ThisClass, WorldTimeSnapshotServerSeconds);
	DOREPLIFETIME(ThisClass, bWorldTimeRunning);
	DOREPLIFETIME(ThisClass, bWorldTimeInitialized);
	DOREPLIFETIME(ThisClass, WorldCalendarSnapshot);
}

void ARobotGameState::Init() const
{
	if (GetNetMode() == NM_Client || GetNetMode() == NM_Standalone)
	{
		UCharacterProfileSubsystem* CharacterProfiles =
			GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>();
		check(CharacterProfiles);
		CharacterProfiles->Req_LoadCharacterProfile();
		const UWorldContextSubsystem* WorldContext =
			GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();
		if (WorldContext && WorldContext->GetCurrentWorld().WorldId.IsEmpty())
		{
			if (UWorldSessionSubsystem* Worlds = GetGameInstance()->GetSubsystem<UWorldSessionSubsystem>())
			{
				Worlds->Req_LoadWorldList();
			}
		}
	}
}

void ARobotGameState::Server_SetWorldTimeSnapshot(const double InTotalSeconds, const bool bInRunning,
	const bool bInInitialized, const FWorldCalendarSnapshot& InCalendarSnapshot, const bool bForceNetUpdate)
{
	if (!HasAuthority() || !FMath::IsFinite(InTotalSeconds))
	{
		return;
	}
	WorldTimeSnapshotSeconds = FMath::Max(0.0, InTotalSeconds);
	WorldTimeSnapshotServerSeconds = GetServerWorldTimeSeconds();
	bWorldTimeRunning = bInRunning;
	bWorldTimeInitialized = bInInitialized;
	const bool bCalendarChanged = !WorldCalendarSnapshot.Equals(InCalendarSnapshot);
	WorldCalendarSnapshot = InCalendarSnapshot;
	if (bCalendarChanged)
	{
		OnWorldCalendarChanged.Broadcast(WorldCalendarSnapshot);
	}
	if (bForceNetUpdate)
	{
		ForceNetUpdate();
	}
}

void ARobotGameState::OnRep_WorldCalendarSnapshot()
{
	OnWorldCalendarChanged.Broadcast(WorldCalendarSnapshot);
}

double ARobotGameState::GetSynchronizedWorldTimeSeconds() const
{
	double Result = FMath::Max(0.0, WorldTimeSnapshotSeconds);
	if (bWorldTimeInitialized && bWorldTimeRunning)
	{
		Result += FMath::Max(0.0, static_cast<double>(GetServerWorldTimeSeconds())
			- WorldTimeSnapshotServerSeconds);
	}
	return Result;
}
