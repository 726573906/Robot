#include "DungeonContainerRefreshBox.h"

#include "Components/BoxComponent.h"
#include "DungeonContainerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"

ADungeonContainerRefreshBox::ADungeonContainerRefreshBox()
{
	bReplicates = true;
	RefreshBox = CreateDefaultSubobject<UBoxComponent>(TEXT("RefreshBox"));
	SetRootComponent(RefreshBox);
	RefreshBox->SetCollisionProfileName(TEXT("Trigger"));
	RefreshBox->SetGenerateOverlapEvents(true);
}

void ADungeonContainerRefreshBox::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		RefreshBox->OnComponentBeginOverlap.AddDynamic(this, &ADungeonContainerRefreshBox::HandleBeginOverlap);
	}
}

void ADungeonContainerRefreshBox::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (!HasAuthority() || TriggerId.IsEmpty()) return;
	const APawn* Pawn = Cast<APawn>(OtherActor);
	ARobotPlayerState* PlayerState = Pawn ? Pawn->GetPlayerState<ARobotPlayerState>() : nullptr;
	if (PlayerState && GetGameInstance())
	{
		if (UDungeonContainerSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UDungeonContainerSubsystem>())
		{
			Subsystem->Server_EnterRefreshTrigger(TriggerId, PlayerState);
		}
	}
}
