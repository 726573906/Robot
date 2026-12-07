#include "RandomEventDropActor.h"

#include "Components/SphereComponent.h"
#include "GameFramework/DamageType.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Character/RobotCharacter.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Modules/Chest/TreasureChestComponent.h"

ARandomEventDropActor::ARandomEventDropActor()
{
	bReplicates = true;
	SetReplicateMovement(true);
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.016f;

	CollisionRoot = CreateDefaultSubobject<USphereComponent>(TEXT("CollisionRoot"));
	SetRootComponent(CollisionRoot);
	CollisionRoot->SetSphereRadius(45.0f);
	CollisionRoot->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	CollisionRoot->SetCollisionObjectType(ECC_PhysicsBody);
	CollisionRoot->SetCollisionResponseToAllChannels(ECR_Block);
	CollisionRoot->SetGenerateOverlapEvents(false);
	CollisionRoot->SetNotifyRigidBodyCollision(true);

	ProjectileMovement = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("ProjectileMovement"));
	ProjectileMovement->UpdatedComponent = CollisionRoot;
	ProjectileMovement->ProjectileGravityScale = 1.0f;
	ProjectileMovement->InitialSpeed = 0.0f;
	ProjectileMovement->MaxSpeed = 5000.0f;
	ProjectileMovement->bShouldBounce = false;
	ProjectileMovement->bRotationFollowsVelocity = false;
	ProjectileMovement->bAutoActivate = false;

	RewardChest = CreateDefaultSubobject<UTreasureChestComponent>(TEXT("RewardChest"));
}

void ARandomEventDropActor::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		if (CollisionRoot) CollisionRoot->OnComponentHit.AddDynamic(this, &ARandomEventDropActor::HandleComponentHit);
		if (ProjectileMovement) ProjectileMovement->OnProjectileStop.AddDynamic(this, &ARandomEventDropActor::HandleProjectileStopped);
		if (bInitialized && !bLanded && ProjectileMovement)
		{
			ProjectileMovement->Velocity = FVector(0.0f, 0.0f, -50.0f);
			ProjectileMovement->Activate(true);
		}
	}
}

void ARandomEventDropActor::Tick(const float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!bExpiring || !GetWorld()) return;
	const double Elapsed = FMath::Max(0.0, GetWorld()->GetTimeSeconds() - ExpireStartWorldTime);
	const float Alpha = FMath::Clamp(static_cast<float>(Elapsed / FMath::Max(0.05f, ExpireDurationSeconds)), 0.0f, 1.0f);
	SetActorScale3D(FMath::Lerp(ExpireOriginalScale, FVector::ZeroVector, Alpha));
	if (HasAuthority() && Alpha >= 1.0f)
	{
		Destroy();
	}
}

void ARandomEventDropActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, DropId);
	DOREPLIFETIME(ThisClass, DamageType);
	DOREPLIFETIME(ThisClass, DamageValue);
	DOREPLIFETIME(ThisClass, KnockbackHorizontal);
	DOREPLIFETIME(ThisClass, KnockbackVertical);
}

void ARandomEventDropActor::Server_InitializeDrop(const FString& InDropId,
	const FTreasureChestData& InitialRewardData, const FRandomEventBoxConfig& Config,
	const FTransform& StartTransform, const bool bRestoreAsLanded)
{
	if (!HasAuthority() || InDropId.IsEmpty()) return;
	DropId = InDropId;
	DamageType = Config.DamageType;
	DamageValue = Config.DamageValue;
	KnockbackHorizontal = Config.KnockbackHorizontal;
	KnockbackVertical = Config.KnockbackVertical;
	bLanded = bRestoreAsLanded;
	bInitialized = true;
	SetActorTransform(StartTransform);
	if (RewardChest)
	{
		RewardChest->Server_SetAllowDeposits(false);
		FTreasureChestData Data = InitialRewardData;
		Data.UniqueId = InDropId;
		RewardChest->Server_SetInitialData(Data);
	}
	if (bLanded && ProjectileMovement)
	{
		ProjectileMovement->StopMovementImmediately();
		ProjectileMovement->Deactivate();
	}
	if (HasActorBegunPlay() && !bLanded && ProjectileMovement)
	{
		ProjectileMovement->Velocity = FVector(0.0f, 0.0f, -50.0f);
		ProjectileMovement->Activate(true);
	}
	ForceNetUpdate();
}

void ARandomEventDropActor::Server_BeginExpireShrink(const float DurationSeconds)
{
	if (!HasAuthority() || !bInitialized || bExpiring) return;
	Multicast_BeginExpireShrink(FMath::Max(0.05f, DurationSeconds));
	SetLifeSpan(FMath::Max(0.05f, DurationSeconds) + 0.1f);
}

void ARandomEventDropActor::HandleComponentHit(UPrimitiveComponent*, AActor* OtherActor,
	UPrimitiveComponent*, FVector, const FHitResult&)
{
	if (!HasAuthority() || !bInitialized || bExpiring || !IsValid(OtherActor)) return;
	if (Cast<ARobotCharacter>(OtherActor))
	{
		ApplyDropImpact(OtherActor);
		if (CollisionRoot)
		{
			// 受击后忽略 Pawn，避免掉落物卡住玩家移动；仍会继续下落并落到地面。
			CollisionRoot->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		}
	}
}

void ARandomEventDropActor::HandleProjectileStopped(const FHitResult&)
{
	if (!HasAuthority() || !bInitialized || bExpiring) return;
	bLanded = true;
	if (ProjectileMovement)
	{
		ProjectileMovement->StopMovementImmediately();
		ProjectileMovement->Deactivate();
	}
}

void ARandomEventDropActor::ApplyDropImpact(AActor* TargetActor)
{
	ARobotCharacter* Player = Cast<ARobotCharacter>(TargetActor);
	if (!Player || ImpactedPlayers.Contains(Player)) return;
	ImpactedPlayers.Add(Player);

	float AppliedDamage = 0.0f;
	if (URobotAbilitySystemComponent* ASC = Cast<URobotAbilitySystemComponent>(
		Player->GetAbilitySystemComponent()))
	{
		AppliedDamage = ASC->Server_ApplyDamage(DamageType, DamageValue, this);
	}
	else
	{
		AppliedDamage = UGameplayStatics::ApplyDamage(Player, DamageValue, GetInstigatorController(),
			this, UDamageType::StaticClass());
	}

	FVector Away = Player->GetActorLocation() - GetActorLocation();
	Away.Z = 0.0f;
	Away = Away.GetSafeNormal();
	if (Away.IsNearlyZero()) Away = FVector::ForwardVector;
	Player->LaunchCharacter(Away * KnockbackHorizontal + FVector::UpVector * KnockbackVertical, true, true);
	Multicast_DropImpact(Player, AppliedDamage, DamageType);
}

void ARandomEventDropActor::Multicast_DropImpact_Implementation(AActor* TargetActor,
	const float AppliedDamage, const FGameplayTag InDamageType)
{
	BP_OnDropImpact(TargetActor, AppliedDamage, InDamageType);
}

void ARandomEventDropActor::Multicast_BeginExpireShrink_Implementation(const float DurationSeconds)
{
	bExpiring = true;
	ExpireDurationSeconds = FMath::Max(0.05f, DurationSeconds);
	ExpireStartWorldTime = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	ExpireOriginalScale = GetActorScale3D();
	BP_OnDropExpireShrinkStarted(ExpireDurationSeconds);
}
