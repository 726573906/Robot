#include "RandomEventBox.h"

#include "Components/BoxComponent.h"
#include "RandomEventBoxSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"

ARandomEventBox::ARandomEventBox()
{
	bReplicates = true;
	TriggerBox = CreateDefaultSubobject<UBoxComponent>(TEXT("TriggerBox"));
	SetRootComponent(TriggerBox);
	TriggerBox->SetBoxExtent(FVector(100.0f));
	TriggerBox->SetCollisionProfileName(TEXT("Trigger"));
	TriggerBox->SetGenerateOverlapEvents(true);
}

void ARandomEventBox::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority() && !BoxId.IsEmpty() && GetGameInstance())
	{
		if (URandomEventBoxSubsystem* Subsystem = GetGameInstance()->GetSubsystem<URandomEventBoxSubsystem>())
		{
			Subsystem->RegisterEventBox(this);
		}
		TriggerBox->OnComponentBeginOverlap.AddDynamic(this, &ARandomEventBox::HandleBeginOverlap);
	}
}

void ARandomEventBox::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority() && GetGameInstance())
	{
		if (URandomEventBoxSubsystem* Subsystem = GetGameInstance()->GetSubsystem<URandomEventBoxSubsystem>())
		{
			Subsystem->UnregisterEventBox(this);
		}
	}
	Super::EndPlay(EndPlayReason);
}

void ARandomEventBox::HandleBeginOverlap(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (!HasAuthority() || BoxId.IsEmpty()) return;
	const APawn* Pawn = Cast<APawn>(OtherActor);
	ARobotPlayerState* PlayerState = Pawn ? Pawn->GetPlayerState<ARobotPlayerState>() : nullptr;
	if (PlayerState && GetGameInstance())
	{
		if (URandomEventBoxSubsystem* Subsystem = GetGameInstance()->GetSubsystem<URandomEventBoxSubsystem>())
		{
			Subsystem->Server_PlayerEnteredEventBox(this, PlayerState);
		}
	}
}
