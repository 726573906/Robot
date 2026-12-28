#include "GameMechanismBase.h"

#include "Components/BoxComponent.h"
#include "Components/ChildActorComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Character/AbilitySystem/Actor/ProjectileBase.h"
#include "Robot/Modules/Mechanism/GameMechanismSubsystem.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogGameMechanism, Log, All);

namespace
{
	bool IsProjectileActor(const AActor* Actor)
	{
		return IsValid(Actor) && Actor->IsA<AProjectileBase>();
	}
}

AGameMechanismBase::AGameMechanismBase()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	SetReplicateMovement(false);

	TriggerComponent = CreateDefaultSubobject<UBoxComponent>(TEXT("MechanismTrigger"));
	RootComponent = TriggerComponent;
	TriggerComponent->SetBoxExtent(TriggerExtent);
	TriggerComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	TriggerComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	TriggerComponent->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
	TriggerComponent->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	TriggerComponent->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Overlap);
	TriggerComponent->SetGenerateOverlapEvents(true);
}

void AGameMechanismBase::BeginPlay()
{
	Super::BeginPlay();
	TriggerComponent->SetBoxExtent(TriggerExtent);

	if (HasAuthority())
	{
		if (MechanismId.IsEmpty())
		{
			UE_LOG(LogGameMechanism, Error, TEXT("Mechanism %s has no configured independent id; it will not participate in persistence."), *GetName());
		}
		TriggerComponent->OnComponentBeginOverlap.AddDynamic(this, &AGameMechanismBase::OnTriggerBeginOverlap);
		TriggerComponent->OnComponentEndOverlap.AddDynamic(this, &AGameMechanismBase::OnTriggerEndOverlap);
		if (bPersistState && !MechanismId.IsEmpty() && GetGameInstance())
		{
			if (UGameMechanismSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UGameMechanismSubsystem>())
			{
				Subsystem->RegisterMechanism(this);
			}
		}
	}

	HandleMechanismStateChanged(MechanismState);
}

void AGameMechanismBase::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority() && GetGameInstance())
	{
		if (UGameMechanismSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UGameMechanismSubsystem>())
		{
			Subsystem->UnregisterMechanism(this);
		}
	}
	Super::EndPlay(EndPlayReason);
}
void AGameMechanismBase::Server_SetMechanismState(const EGameMechanismState NewState)
{
	if (HasAuthority())
	{
		SetMechanismStateInternal(NewState, bPersistState);
	}
}

void AGameMechanismBase::SetStatePersistenceEnabled(const bool bEnabled)
{
	if (!HasAuthority()) return;
	if (bPersistState == bEnabled) return;
	bPersistState = bEnabled;
	if (GetGameInstance())
	{
		if (UGameMechanismSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UGameMechanismSubsystem>())
		{
			if (bPersistState)
			{
				Subsystem->RegisterMechanism(this);
			}
			else
			{
				Subsystem->UnregisterMechanism(this);
			}
		}
	}
	if (!bPersistState)
	{
		SetMechanismStateInternal(EGameMechanismState::Closed, false);
	}
}
void AGameMechanismBase::ApplyLoadedMechanismState(const EGameMechanismState NewState)
{
	if (HasAuthority())
	{
		SetMechanismStateInternal(NewState, false);
	}
}

void AGameMechanismBase::BP_OnMechanismStateChanged_Implementation(EGameMechanismState NewState)
{
}

bool AGameMechanismBase::Server_IsPawnInRange(const APawn* Pawn) const
{
	if (!HasAuthority() || !IsValid(Pawn) || !FMath::IsFinite(InteractionRange) || InteractionRange <= 0.0f)
	{
		return false;
	}
	return FVector::DistSquared(GetActorLocation(), Pawn->GetActorLocation()) <= FMath::Square(InteractionRange);
}

void AGameMechanismBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AGameMechanismBase, MechanismId);
	DOREPLIFETIME(AGameMechanismBase, MechanismState);
}

void AGameMechanismBase::HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
}

void AGameMechanismBase::HandleTriggerEndOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
}

void AGameMechanismBase::HandleMechanismStateChanged(const EGameMechanismState NewState)
{
	SetTriggerEnabled(NewState == EGameMechanismState::Closed);
}

bool AGameMechanismBase::CanTriggerMechanism() const
{
	return HasAuthority() && MechanismState == EGameMechanismState::Closed;
}

void AGameMechanismBase::SetTriggerEnabled(const bool bEnabled)
{
	if (!TriggerComponent) return;
	TriggerComponent->SetCollisionEnabled(bEnabled ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
	TriggerComponent->SetGenerateOverlapEvents(bEnabled);
}

void AGameMechanismBase::OpenMechanism()
{
	SetMechanismStateInternal(EGameMechanismState::Open, bPersistState);
}

void AGameMechanismBase::CloseMechanism()
{
	SetMechanismStateInternal(EGameMechanismState::Closed, bPersistState);
}

void AGameMechanismBase::SetMechanismStateInternal(const EGameMechanismState NewState, const bool bPersist)
{
	if (!HasAuthority()) return;
	if (MechanismState == NewState)
	{
		return;
	}
	MechanismState = NewState;
	HandleMechanismStateChanged(NewState);
	BroadcastMechanismStateChanged(NewState);
	ForceNetUpdate();
	if (bPersist && bPersistState && GetGameInstance())
	{
		if (UGameMechanismSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UGameMechanismSubsystem>())
		{
			Subsystem->Server_RecordMechanismState(this, NewState);
		}
	}
}

void AGameMechanismBase::OnTriggerBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	if (CanTriggerMechanism() && IsValid(OtherActor))
	{
		HandleTriggerBeginOverlap(OtherActor, OtherComp);
	}
}

void AGameMechanismBase::OnTriggerEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex)
{
	if (IsValid(OtherActor))
	{
		HandleTriggerEndOverlap(OtherActor, OtherComp);
	}
}

void AGameMechanismBase::OnRep_MechanismState(EGameMechanismState PreviousState)
{
	HandleMechanismStateChanged(MechanismState);
	BroadcastMechanismStateChanged(MechanismState);
}

void AGameMechanismBase::BroadcastMechanismStateChanged(const EGameMechanismState NewState)
{
	OnMechanismStateChanged.Broadcast(this, NewState);
	BP_OnMechanismStateChanged(NewState);
}

AGameMechanismCollisionObject::AGameMechanismCollisionObject()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	CollisionComponent = CreateDefaultSubobject<UBoxComponent>(TEXT("CollisionObjectTrigger"));
	RootComponent = CollisionComponent;
	CollisionComponent->SetBoxExtent(FVector(50.0f));
	CollisionComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	CollisionComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	CollisionComponent->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
	CollisionComponent->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	CollisionComponent->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Overlap);
	CollisionComponent->SetGenerateOverlapEvents(true);
}

void AGameMechanismCollisionObject::BeginPlay()
{
	Super::BeginPlay();
}

bool AGameMechanismCollisionObject::MatchesCollisionObjectId(const FString& ExpectedId) const
{
	return !ExpectedId.IsEmpty() && CollisionObjectId == ExpectedId;
}

void AGameMechanismCollisionObject::Server_Consume()
{
	if (HasAuthority())
	{
		SetActorEnableCollision(false);
		SetActorHiddenInGame(true);
		Destroy();
	}
}

void AGameMechanismCollisionObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AGameMechanismCollisionObject, CollisionObjectId);
}

AGameMechanismSkill::AGameMechanismSkill()
{
}

void AGameMechanismSkill::HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
	if (!IsProjectileActor(OtherActor) || !Type.IsValid()) return;
	const AProjectileBase* Projectile = Cast<AProjectileBase>(OtherActor);
	if (Projectile && Projectile->GetDamageTypesSnapshot().HasTagExact(Type))
	{
		OpenMechanism();
	}
}

AGameMechanismStonePile::AGameMechanismStonePile()
{
}

void AGameMechanismStonePile::BeginPlay()
{
	RemainingOverlapCount = FMath::Max(1, OverlapCount);
	Super::BeginPlay();
}

void AGameMechanismStonePile::HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
	if (!IsProjectileActor(OtherActor) || RemainingOverlapCount <= 0) return;
	--RemainingOverlapCount;
	ForceNetUpdate();
	if (RemainingOverlapCount <= 0)
	{
		OpenMechanism();
	}
}

void AGameMechanismStonePile::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AGameMechanismStonePile, RemainingOverlapCount);
}

AGameMechanismIdCollision::AGameMechanismIdCollision()
{
}

void AGameMechanismIdCollision::HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
	AGameMechanismCollisionObject* CollisionObject = Cast<AGameMechanismCollisionObject>(OtherActor);
	if (!CollisionObject || !CollisionObject->MatchesCollisionObjectId(RequiredCollisionObjectId) || PendingCollisionObject.IsValid())
	{
		return;
	}
	PendingCollisionObject = CollisionObject;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(ActivationTimer, this,
			&AGameMechanismIdCollision::CompleteDelayedActivation, FMath::Max(0.1f, ActivationDelaySeconds), false);
	}
}

void AGameMechanismIdCollision::CompleteDelayedActivation()
{
	AGameMechanismCollisionObject* CollisionObject = PendingCollisionObject.Get();
	PendingCollisionObject.Reset();
	if (!CollisionObject || !IsValid(CollisionObject) || !CanTriggerMechanism()) return;
	OpenMechanism();
	CollisionObject->Server_Consume();
}

AGameMechanismStateNumber::AGameMechanismStateNumber()
{
}

void AGameMechanismStateNumber::BeginPlay()
{
	CurrentNumber = FMath::Clamp(DefaultNumber, 0, 3);
	OpenNumber = FMath::Clamp(OpenNumber, 0, 3);
	Super::BeginPlay();
}

void AGameMechanismStateNumber::HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
	if (!OtherActor || !OtherActor->IsA<APawn>()) return;
	if (CurrentNumber == FMath::Clamp(OpenNumber, 0, 3))
	{
		OpenMechanism();
		return;
	}
	// CurrentNumber 是运行时机关拨盘位置；DefaultNumber 只作为初始配置，不写入机关存档。
	CurrentNumber = (CurrentNumber + 1) % 4;
	ForceNetUpdate();
}

void AGameMechanismStateNumber::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AGameMechanismStateNumber, CurrentNumber);
}

AGameMechanismMeditation::AGameMechanismMeditation()
{
}

void AGameMechanismMeditation::HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
	APawn* Pawn = Cast<APawn>(OtherActor);
	if (!Pawn || MeditatingPawn.IsValid()) return;
	MeditatingPawn = Pawn;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(MeditationTimer, this,
			&AGameMechanismMeditation::CompleteMeditation, FMath::Max(0.1f, MeditationSeconds), false);
	}
}

void AGameMechanismMeditation::HandleTriggerEndOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp)
{
	if (OtherActor == MeditatingPawn.Get())
	{
		MeditatingPawn.Reset();
		if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(MeditationTimer);
	}
}

void AGameMechanismMeditation::CompleteMeditation()
{
	APawn* Pawn = MeditatingPawn.Get();
	MeditatingPawn.Reset();
	if (!Pawn || !TriggerComponent || !TriggerComponent->IsOverlappingActor(Pawn) || !CanTriggerMechanism()) return;
	OpenMechanism();
}

AGameMechanismPassword::AGameMechanismPassword()
{
}

bool AGameMechanismPassword::Server_SubmitPassword(APawn* RequestingPawn, const TArray<int32>& InputDigits)
{
	if (!HasAuthority() || !RequestingPawn || !CanTriggerMechanism() || !Server_IsPawnInRange(RequestingPawn)
		|| PasswordDigits.Num() != 4 || InputDigits.Num() != PasswordDigits.Num())
	{
		return false;
	}
	for (const int32 Digit : PasswordDigits)
	{
		if (Digit < 0 || Digit > 9) return false;
	}
	for (const int32 Digit : InputDigits)
	{
		if (Digit < 0 || Digit > 9) return false;
	}
	if (PasswordDigits != InputDigits) return false;
	OpenMechanism();
	return true;
}

AGameMechanismCombination::AGameMechanismCombination()
{
}

void AGameMechanismCombination::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		BindChildMechanisms();
		RefreshCombinationState();
	}
}

void AGameMechanismCombination::RefreshCombinationState()
{
	if (!HasAuthority()) return;
	if (ChildActorComponents.Num() == 0)
	{
		SetMechanismStateInternal(EGameMechanismState::Closed, true);
		return;
	}
	bool bAllOpen = true;
	for (const TObjectPtr<UChildActorComponent>& ChildComponent : ChildActorComponents)
	{
		const AGameMechanismBase* Child = ChildComponent ? Cast<AGameMechanismBase>(ChildComponent->GetChildActor()) : nullptr;
		if (!Child || !Child->IsMechanismOpen())
		{
			bAllOpen = false;
			break;
		}
	}
	SetMechanismStateInternal(bAllOpen ? EGameMechanismState::Open : EGameMechanismState::Closed, true);
}

void AGameMechanismCombination::HandleChildMechanismStateChanged(AGameMechanismBase* Child, EGameMechanismState NewState)
{
	RefreshCombinationState();
}

void AGameMechanismCombination::BindChildMechanisms()
{
	TArray<UChildActorComponent*> Components;
	GetComponents<UChildActorComponent>(Components);
	ChildActorComponents.Reset();
	for (UChildActorComponent* Component : Components)
	{
		if (!Component) continue;
		ChildActorComponents.Add(Component);
		if (AGameMechanismBase* Child = Cast<AGameMechanismBase>(Component->GetChildActor()))
		{
			// 组合机关只保存自己的最终状态，子机关状态由本次运行重新组合，不单独落盘。
			Child->SetStatePersistenceEnabled(false);
			Child->OnMechanismStateChanged.AddDynamic(this, &AGameMechanismCombination::HandleChildMechanismStateChanged);
		}
	}
}