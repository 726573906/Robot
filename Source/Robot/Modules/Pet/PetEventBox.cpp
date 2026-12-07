#include "PetEventBox.h"

#include "Components/BoxComponent.h"
#include "PetActor.h"
#include "PetSubsystem.h"
#include "Net/UnrealNetwork.h"

APetEventBox::APetEventBox()
{
	bReplicates = true;
	EventBox = CreateDefaultSubobject<UBoxComponent>(TEXT("EventBox"));
	SetRootComponent(EventBox);
	EventBox->SetBoxExtent(FVector(200.0f));
	EventBox->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	EventBox->SetCollisionResponseToAllChannels(ECR_Overlap);
	EventBox->SetGenerateOverlapEvents(true);
}

void APetEventBox::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, EventId);
}

void APetEventBox::SetEventId(const FName NewEventId)
{
	if (!HasAuthority() || EventId == NewEventId)
	{
		return;
	}
	EventId = NewEventId;
	ForceNetUpdate();
	if (EventId.IsNone()) return;
	TArray<AActor*> OverlappingPets;
	EventBox->GetOverlappingActors(OverlappingPets, APetActor::StaticClass());
	for (AActor* Actor : OverlappingPets) TriggerForPet(Cast<APetActor>(Actor));
}

void APetEventBox::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		EventBox->OnComponentBeginOverlap.AddDynamic(this, &APetEventBox::HandleBeginOverlap);
	}
}

void APetEventBox::HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, const int32 OtherBodyIndex, const bool bFromSweep, const FHitResult& SweepResult)
{
	APetActor* Pet = Cast<APetActor>(OtherActor);
	TriggerForPet(Pet);
}

void APetEventBox::TriggerForPet(APetActor* Pet) const

{
	if (!Pet || EventId.IsNone() || !GetGameInstance())
	{
		return;
	}
	if (UPetSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UPetSubsystem>())
	{
		Subsystem->Server_TriggerPetEvent(Pet, EventId);
	}
}
