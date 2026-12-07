#include "MonsterCharacter.h"

#include "AbilitySystemInterface.h"
#include "AbilitySystemComponent.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/DamageType.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Perception/AISense_Damage.h"
#include "MonsterAIController.h"
#include "MonsterAttributeComponent.h"
#include "MonsterRuntimeComponent.h"
#include "MonsterSubsystem.h"
#include "MonsterTags.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Task/BaseTaskComponent.h"
#include "Robot/Modules/Task/TaskTypes.h"
#include "Robot/Modules/Chest/Data/TreasureChestData.h"
#include "Robot/Modules/Chest/TreasureChestComponent.h"
#include "Robot/Modules/Chest/TreasureChestSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"

namespace
{
	ARobotPlayerState* ResolveInstigatorPlayerState(AActor* InstigatorActor)
	{
		if (ARobotPlayerState* DirectState = Cast<ARobotPlayerState>(InstigatorActor))
		{
			return DirectState;
		}
		if (const AController* Controller = Cast<AController>(InstigatorActor))
		{
			return Cast<ARobotPlayerState>(Controller->PlayerState);
		}
		if (const APawn* Pawn = Cast<APawn>(InstigatorActor))
		{
			const AController* Controller = Pawn->GetController();
			return Controller ? Cast<ARobotPlayerState>(Controller->PlayerState) : nullptr;
		}
		return nullptr;
	}
}

AMonsterCharacter::AMonsterCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bReplicates = true;
	SetReplicateMovement(true);
	SetNetUpdateFrequency(30.0f);
	AIControllerClass = AMonsterAIController::StaticClass();
	AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
	bUseControllerRotationYaw = false;
	GetCharacterMovement()->bOrientRotationToMovement = true;
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 420.0f, 0.0f);

	AttributeComponent = CreateDefaultSubobject<UMonsterAttributeComponent>(TEXT("MonsterAttributes"));
	RuntimeComponent = CreateDefaultSubobject<UMonsterRuntimeComponent>(TEXT("MonsterRuntime"));
	AbilitySystemComponent = CreateDefaultSubobject<UAbilitySystemComponent>(TEXT("MonsterAbilitySystem"));
	AbilitySystemComponent->SetIsReplicated(true);
	AbilitySystemComponent->SetReplicationMode(EGameplayEffectReplicationMode::Minimal);
	RewardChestComponent = CreateDefaultSubobject<UTreasureChestComponent>(TEXT("RewardChest"));
}

void AMonsterCharacter::BeginPlay()
{
	Super::BeginPlay();
	if (AbilitySystemComponent) AbilitySystemComponent->InitAbilityActorInfo(this, this);
	AttributeComponent->OnDamageApplied.RemoveAll(this);
	AttributeComponent->OnDamageApplied.AddDynamic(this, &AMonsterCharacter::HandleDamageApplied);
	AttributeComponent->OnDeath.RemoveAll(this);
	AttributeComponent->OnDeath.AddDynamic(this, &AMonsterCharacter::HandleDeath);
}

void AMonsterCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority() && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UMonsterSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMonsterSubsystem>())
		{
			Subsystem->NotifyMonsterRemoved(this, EndPlayReason);
		}
	}
	Super::EndPlay(EndPlayReason);
}

void AMonsterCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, SpawnId);
	DOREPLIFETIME(ThisClass, MonsterId);
	DOREPLIFETIME(ThisClass, ReplicatedTeamId);
	DOREPLIFETIME(ThisClass, PresentationMesh);
	DOREPLIFETIME(ThisClass, PresentationAnimClass);
	DOREPLIFETIME(ThisClass, PresentationMeshScale);
}

float AMonsterCharacter::TakeDamage(const float DamageAmount, const FDamageEvent& DamageEvent,
	AController* EventInstigator, AActor* DamageCauser)
{
	const float SuperDamage = Super::TakeDamage(DamageAmount, DamageEvent, EventInstigator, DamageCauser);
	AActor* InstigatorActor = EventInstigator && EventInstigator->GetPawn()
		? EventInstigator->GetPawn() : DamageCauser;
	const float Applied = Server_ApplyMonsterDamage(RobotDamageTags::DamageType_Structure,
		FMath::Max(DamageAmount, SuperDamage), InstigatorActor);
	return Applied;
}

FGenericTeamId AMonsterCharacter::GetGenericTeamId() const
{
	if (HasAuthority() && !Definition.MonsterId.IsNone())
	{
		return FGenericTeamId(static_cast<uint8>(FMath::Clamp(Definition.AI.TeamId, 0, 254)));
	}
	return ReplicatedTeamId == FGenericTeamId::NoTeam.GetId()
		? FGenericTeamId::NoTeam : FGenericTeamId(ReplicatedTeamId);
}

ETeamAttitude::Type AMonsterCharacter::GetTeamAttitudeTowards(const AActor& Other) const
{
	const IGenericTeamAgentInterface* OtherTeam = Cast<const IGenericTeamAgentInterface>(&Other);
	if (!OtherTeam) return ETeamAttitude::Neutral;
	const FGenericTeamId OtherTeamId = OtherTeam->GetGenericTeamId();
	if (OtherTeamId.GetId() == FGenericTeamId::NoTeam.GetId()) return ETeamAttitude::Neutral;
	if (OtherTeamId.GetId() == GetGenericTeamId().GetId()) return ETeamAttitude::Friendly;
	return Definition.AI.HostileTeamIds.Contains(static_cast<int32>(OtherTeamId.GetId()))
		? ETeamAttitude::Hostile : ETeamAttitude::Neutral;
}

UAbilitySystemComponent* AMonsterCharacter::GetAbilitySystemComponent() const
{
	return AbilitySystemComponent;
}

bool AMonsterCharacter::Server_InitializeMonster(const FName InSpawnId,
	const FMonsterDefinition& InDefinition, const TArray<FVector>& PatrolPoints,
	const FVector& AnchorLocation, const TMap<FGameplayTag, float>& RestoredAttributes)
{
	if (!HasAuthority() || InSpawnId.IsNone() || InDefinition.MonsterId.IsNone()) return false;
	SpawnId = InSpawnId;
	MonsterId = InDefinition.MonsterId;
	ReplicatedTeamId = static_cast<uint8>(FMath::Clamp(InDefinition.AI.TeamId, 0, 254));
	Definition = InDefinition;
	PresentationMesh = InDefinition.Presentation.Mesh.IsNull()
		? nullptr : InDefinition.Presentation.Mesh.LoadSynchronous();
	PresentationAnimClass = InDefinition.Presentation.AnimClass.IsNull()
		? nullptr : InDefinition.Presentation.AnimClass.LoadSynchronous();
	PresentationMeshScale = InDefinition.Presentation.MeshScale;
	ApplyPresentation();
	if (!AttributeComponent->Server_InitializeAttributes(InDefinition.Attributes, RestoredAttributes)) return false;
	RuntimeComponent->Server_Initialize(InDefinition, PatrolPoints, AnchorLocation);
	ForceNetUpdate();
	return true;
}

float AMonsterCharacter::Server_ApplyMonsterDamage(const FGameplayTag DamageType, const float Damage,
	AActor* InstigatorActor)
{
	return HasAuthority() && AttributeComponent
		? AttributeComponent->Server_ApplyDamage(DamageType, Damage, InstigatorActor) : 0.0f;
}

bool AMonsterCharacter::Server_InitializeRewardChest(const FString& RewardChestId)
{
	if (!HasAuthority() || !RewardChestComponent || RewardChestId.IsEmpty()
		|| Definition.Reward.ItemId.IsEmpty() || Definition.Reward.ItemCount <= 0)
	{
		return false;
	}
	FTreasureChestData ChestData;
	ChestData.UniqueId = RewardChestId;
	ChestData.bOpened = false;
	ChestData.bDepleted = false;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	const int64 MaxStack = InventorySubsystem
		? InventorySubsystem->GetItemMaxStack(Definition.Reward.ItemId) : 0;
	int64 Remaining = Definition.Reward.ItemCount;
	int32 Slot = 0;
	while (Remaining > 0)
	{
		FItemData& RewardItem = ChestData.ItemDatas.AddDefaulted_GetRef();
		RewardItem.Slot = Slot++;
		RewardItem.ItemId = Definition.Reward.ItemId;
		RewardItem.Count = MaxStack > 0 ? FMath::Min(Remaining, MaxStack) : Remaining;
		Remaining -= RewardItem.Count;
	}
	RewardChestComponent->Server_SetAllowDeposits(false);
	RewardChestComponent->Server_SetInitialData(ChestData);
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UTreasureChestSubsystem* ChestSubsystem = GameInstance->GetSubsystem<UTreasureChestSubsystem>())
		{
			ChestSubsystem->SetChestData(ChestData);
			ChestSubsystem->RegisterChest(RewardChestComponent);
		}
	}
	return true;
}

void AMonsterCharacter::Server_ApplyAttackToTarget(AActor* Target)
{
	if (!HasAuthority() || !IsValid(Target) || !AttributeComponent || AttributeComponent->IsDead()) return;
	const float AttributePower = AttributeComponent->GetAttackPower();
	const float Damage = AttributePower > 0.0f ? AttributePower : Definition.Combat.BaseDamage;
	if (!FMath::IsFinite(Damage) || Damage <= 0.0f) return;
	const FGameplayTag DamageType = Definition.Combat.DamageType.IsValid()
		? Definition.Combat.DamageType : RobotDamageTags::DamageType_Structure;
	if (AMonsterCharacter* OtherMonster = Cast<AMonsterCharacter>(Target))
	{
		OtherMonster->Server_ApplyMonsterDamage(DamageType, Damage, this);
		return;
	}
	if (IAbilitySystemInterface* Interface = Cast<IAbilitySystemInterface>(Target))
	{
		if (URobotAbilitySystemComponent* ASC = Cast<URobotAbilitySystemComponent>(Interface->GetAbilitySystemComponent()))
		{
			ASC->Server_ApplyDamage(DamageType, Damage, this);
			return;
		}
	}
	UGameplayStatics::ApplyDamage(Target, Damage, GetController(), this, UDamageType::StaticClass());
}

void AMonsterCharacter::Server_BeginAttackPresentation()
{
	if (!HasAuthority()) return;
	AActor* Target = RuntimeComponent ? RuntimeComponent->GetTargetActor() : nullptr;
	if (Target)
	{
		const FVector Direction = Target->GetActorLocation() - GetActorLocation();
		if (!Direction.IsNearlyZero()) SetActorRotation(Direction.Rotation());
	}
	UAnimMontage* Montage = nullptr;
	if (RuntimeComponent && !RuntimeComponent->IsStateTreeDriven()
		&& !Definition.Combat.AttackMontage.IsNull())
	{
		Montage = Definition.Combat.AttackMontage.LoadSynchronous();
	}
	Multicast_PlayAttackPresentation(Montage, Target, Definition.Combat.AttackEventTag.IsValid()
		? Definition.Combat.AttackEventTag : MonsterTags::Event_Attack);
}

bool AMonsterCharacter::Server_PlayPresentationMontage(UAnimMontage* Montage)
{
	if (!HasAuthority() || !Montage) return false;
	Multicast_PlayMontage(Montage);
	return true;
}

void AMonsterCharacter::Multicast_PlayAttackPresentation_Implementation(UAnimMontage* Montage,
	AActor* Target, const FGameplayTag AttackEventTag)
{
	if (Montage) PlayAnimMontage(Montage);
	OnAttackPresentation.Broadcast(Target, AttackEventTag);
}

void AMonsterCharacter::Multicast_PlayDeathPresentation_Implementation(UAnimMontage* Montage)
{
	if (Montage) PlayAnimMontage(Montage);
}

void AMonsterCharacter::Multicast_PlayMontage_Implementation(UAnimMontage* Montage)
{
	if (Montage) PlayAnimMontage(Montage);
}

void AMonsterCharacter::OnRep_Presentation()
{
	ApplyPresentation();
}

void AMonsterCharacter::ApplyPresentation()
{
	if (USkeletalMeshComponent* MeshComponent = GetMesh())
	{
		if (PresentationMesh) MeshComponent->SetSkeletalMesh(PresentationMesh);
		if (PresentationAnimClass) MeshComponent->SetAnimInstanceClass(PresentationAnimClass);
		MeshComponent->SetRelativeScale3D(FVector(FMath::Max(0.01f, PresentationMeshScale)));
	}
}

void AMonsterCharacter::HandleDamageApplied(AActor* InstigatorActor, FGameplayTag DamageType,
	float RequestedDamage, float AppliedDamage)
{
	if (!HasAuthority() || !RuntimeComponent || AppliedDamage <= 0.0f) return;
	if (IsValid(InstigatorActor) && InstigatorActor != this)
	{
		LastDamageInstigator = InstigatorActor;
	}
	if (GetWorld() && IsValid(InstigatorActor))
	{
		UAISense_Damage::ReportDamageEvent(GetWorld(), this, InstigatorActor, AppliedDamage,
			InstigatorActor->GetActorLocation(), GetActorLocation());
	}
	RuntimeComponent->Server_NotifyDamaged(InstigatorActor);
	if (HasAuthority() && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UMonsterSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMonsterSubsystem>())
		{
			Subsystem->NotifyMonsterAttributesChanged(this);
		}
	}
}

void AMonsterCharacter::HandleDeath(AActor* MonsterActor)
{
	if (bDeathHandled) return;
	bDeathHandled = true;
	if (HasAuthority())
	{
		UAnimMontage* DeathMontage = nullptr;
		if (!Definition.Combat.DeathMontage.IsNull())
		{
			DeathMontage = Definition.Combat.DeathMontage.LoadSynchronous();
		}
		Multicast_PlayDeathPresentation(DeathMontage);
	}
	if (RuntimeComponent) RuntimeComponent->Server_HandleDeath();
	GetCharacterMovement()->StopMovementImmediately();
	GetCharacterMovement()->DisableMovement();
	SetActorEnableCollision(false);
	OnMonsterDied.Broadcast(this);
	if (HasAuthority())
	{
		if (GetWorld() && GetWorld()->GetGameInstance())
		{
			if (UMonsterSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMonsterSubsystem>())
			{
				Subsystem->NotifyMonsterDied(this);
			}
			ARobotPlayerState* KillerState = ResolveInstigatorPlayerState(LastDamageInstigator.Get());
			if (KillerState)
			{
				if (UTaskSubsystem* Tasks = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
				{
					// Task configuration targets the stable gameplay MonsterId. RewardId belongs to the
					// loot pipeline and must not change which kill tasks this monster advances.
					const FName TaskMonsterId = MonsterId.IsNone() ? Definition.MonsterId : MonsterId;
					if (!TaskMonsterId.IsNone())
					{
						Tasks->Server_NotifyGameplayEvent(KillerState->GetUniqueId(), RobotTaskEvents::Kill,
							TaskMonsterId.ToString());
					}
				}
			}
		}
	}
	// 尸体必须一直保留到刷新点真正复活；由 UMonsterSubsystem 在清理奖励存档后销毁。
}
