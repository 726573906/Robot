#include "DungeonContainerRefreshBox.h"

#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "DungeonContainerSubsystem.h"
#include "Robot/Core/Map/MapManagerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"

ADungeonContainerRefreshBox::ADungeonContainerRefreshBox()
{
	bReplicates = true;
	RefreshBox = CreateDefaultSubobject<UBoxComponent>(TEXT("RefreshBox"));
	SetRootComponent(RefreshBox);
	RefreshBox->SetCollisionProfileName(TEXT("Trigger"));
	RefreshBox->SetGenerateOverlapEvents(true);
	DungeonEntryPoint = CreateDefaultSubobject<USceneComponent>(TEXT("DungeonEntryPoint"));
	DungeonEntryPoint->SetupAttachment(RefreshBox);
}

void ADungeonContainerRefreshBox::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		RefreshBox->OnComponentBeginOverlap.AddDynamic(this, &ADungeonContainerRefreshBox::HandleBeginOverlap);
		if (bTrackWorldDungeonArea && !bLoadDungeonOnOverlap)
		{
			RefreshBox->OnComponentEndOverlap.AddDynamic(this, &ADungeonContainerRefreshBox::HandleEndOverlap);
		}
		if (!DungeonMapId.IsNone() && GetGameInstance())
		{
			if (UMapManagerSubsystem* MapManager = GetGameInstance()->GetSubsystem<UMapManagerSubsystem>())
			{
				MapManager->RegisterDungeonEntryPoint(DungeonMapId, DungeonEntryPoint);
			}
		}
	}
}

void ADungeonContainerRefreshBox::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority() && !DungeonMapId.IsNone() && GetGameInstance())
	{
		if (UMapManagerSubsystem* MapManager = GetGameInstance()->GetSubsystem<UMapManagerSubsystem>())
		{
			MapManager->UnregisterDungeonEntryPoint(DungeonMapId, DungeonEntryPoint);
		}
	}
	Super::EndPlay(EndPlayReason);
}

void ADungeonContainerRefreshBox::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (!HasAuthority()) return;
	const APawn* Pawn = Cast<APawn>(OtherActor);
	ARobotPlayerState* PlayerState = Pawn ? Pawn->GetPlayerState<ARobotPlayerState>() : nullptr;
	ARobotPlayerController* Controller = Pawn ? Cast<ARobotPlayerController>(Pawn->GetController()) : nullptr;
	if (!TriggerId.IsEmpty() && PlayerState && GetGameInstance())
	{
		if (UDungeonContainerSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UDungeonContainerSubsystem>())
		{
			Subsystem->Server_EnterRefreshTrigger(TriggerId, PlayerState);
		}
	}
	if (!Controller || DungeonMapId.IsNone()) return;
	if (bLoadDungeonOnOverlap)
	{
		if (!Controller->IsUsingDungeonMap(DungeonMapId))
		{
			Controller->Req_LoadLevel(DungeonMapId);
		}
	}
	else if (bTrackWorldDungeonArea)
	{
		Controller->Server_EnterWorldDungeon(DungeonMapId);
	}
}

void ADungeonContainerRefreshBox::HandleEndOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32)
{
	if (!HasAuthority() || !bTrackWorldDungeonArea || bLoadDungeonOnOverlap || DungeonMapId.IsNone()) return;
	const APawn* Pawn = Cast<APawn>(OtherActor);
	if (ARobotPlayerController* Controller = Pawn ? Cast<ARobotPlayerController>(Pawn->GetController()) : nullptr)
	{
		Controller->Server_LeaveWorldDungeon(DungeonMapId);
	}
}
