#include "MechanicalCoreProjectile.h"

#include "MechanicalCoreActor.h"
#include "Net/UnrealNetwork.h"

AMechanicalCoreProjectile::AMechanicalCoreProjectile()
{
	SetReplicates(true);
}

void AMechanicalCoreProjectile::InitializeMechanicalCoreProjectile(const FString& InCoreKey,
	const FMechanicalCoreProjectileConfig& InConfig, const float InDamage)
{
	SourceCoreKey = InCoreKey;
	ProjectileConfig = InConfig;
	ProjectileHealth = FMath::Max(0.0001f, InConfig.Health);
	Speed = FMath::Max(1.0f, InConfig.Speed);
	MaxLifeTime = FMath::Max(0.01f, InConfig.LifeTime);
	DamageSnapshot = FMath::Max(0.0f, InDamage * FMath::Max(0.0f, InConfig.DamageMultiplier));
	if (CollisionComponent)
	{
		CollisionComponent->SetCollisionObjectType(InConfig.ProjectileCollisionChannel);
		CollisionComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
		CollisionComponent->SetCollisionResponseToChannel(InConfig.ProjectileCollisionChannel, ECR_Overlap);
		CollisionComponent->SetCollisionResponseToChannel(InConfig.CoreCollisionChannel, ECR_Overlap);
		CollisionComponent->SetCollisionResponseToChannel(InConfig.ProjectileDestroyCollisionChannel, ECR_Overlap);
		CollisionComponent->SetCollisionResponseToChannel(InConfig.DamageCollisionChannel, ECR_Overlap);
		CollisionComponent->SetGenerateOverlapEvents(true);
	}
	if (MovementComponent)
	{
		MovementComponent->InitialSpeed = Speed;
		MovementComponent->MaxSpeed = Speed;
	}
}

bool AMechanicalCoreProjectile::ApplyProjectileCollisionDamage(const float Damage,
	const EMechanicalCoreProjectileDestroyReason DestroyReason)
{
	if (!HasAuthority() || !FMath::IsFinite(Damage) || Damage <= 0.0f || ProjectileHealth <= 0.0f)
	{
		return false;
	}
	ProjectileHealth = FMath::Max(0.0f, ProjectileHealth - Damage);
	if (ProjectileHealth <= UE_KINDA_SMALL_NUMBER)
	{
		DestroyWithReason(DestroyReason);
	}
	else
	{
		ForceNetUpdate();
	}
	return true;
}

void AMechanicalCoreProjectile::HandleLifeTimerExpired()
{
	DestroyWithReason(EMechanicalCoreProjectileDestroyReason::LifeExpired);
}

void AMechanicalCoreProjectile::HandleOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	if (!HasAuthority() || !IsValid(OtherActor) || OtherActor == GetOwner() || OtherActor == GetInstigator()
		|| OtherActor->GetOwner() == GetOwner())
	{
		return;
	}
	if (AMechanicalCoreProjectile* OtherProjectile = Cast<AMechanicalCoreProjectile>(OtherActor))
	{
		const float OtherDamage = OtherProjectile->GetDamageSnapshot();
		OtherProjectile->ApplyProjectileCollisionDamage(DamageSnapshot,
			EMechanicalCoreProjectileDestroyReason::HitCoreProjectile);
		ApplyProjectileCollisionDamage(OtherDamage,
			EMechanicalCoreProjectileDestroyReason::HitCoreProjectile);
		return;
	}
	if (OtherComp && OtherComp->GetCollisionObjectType() == ProjectileConfig.CoreCollisionChannel)
	{
		if (AMechanicalCoreActor* CoreActor = Cast<AMechanicalCoreActor>(OtherActor))
		{
			if (CoreActor->Server_ApplyIncomingDamage(DamageTypesSnapshot, DamageSnapshot, GetInstigator()))
			{
				DestroyWithReason(EMechanicalCoreProjectileDestroyReason::HitCoreTarget);
				return;
			}
		}
	}
	if (OtherComp && OtherComp->GetCollisionObjectType() == ProjectileConfig.DamageCollisionChannel)
	{
		if (ProjectileConfig.bDestroyTargetOnHit)
		{
			OtherActor->Destroy();
			DestroyWithReason(EMechanicalCoreProjectileDestroyReason::HitDamageTarget);
			return;
		}
		AProjectileBase::HandleOverlap(OverlappedComponent, OtherActor, OtherComp, OtherBodyIndex,
			bFromSweep, SweepResult);
		return;
	}
	if (OtherComp && OtherComp->GetCollisionObjectType() == ProjectileConfig.ProjectileDestroyCollisionChannel)
	{
		DestroyWithReason(EMechanicalCoreProjectileDestroyReason::HitDestroyTarget);
		return;
	}
	DestroyWithReason(EMechanicalCoreProjectileDestroyReason::HitDestroyTarget);
}

void AMechanicalCoreProjectile::OnRep_ProjectileHealth()
{
}

void AMechanicalCoreProjectile::Multicast_OnMechanicalCoreProjectileDestroyed_Implementation(
	const EMechanicalCoreProjectileDestroyReason Reason)
{
	BP_OnMechanicalCoreProjectileDestroyed(Reason);
}

void AMechanicalCoreProjectile::DestroyWithReason(const EMechanicalCoreProjectileDestroyReason Reason)
{
	if (bDestroyEventSent)
	{
		return;
	}
	bDestroyEventSent = true;
	Multicast_OnMechanicalCoreProjectileDestroyed(Reason);
	Destroy();
}

void AMechanicalCoreProjectile::BP_OnMechanicalCoreProjectileDestroyed_Implementation(
	EMechanicalCoreProjectileDestroyReason)
{
}

void AMechanicalCoreProjectile::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AMechanicalCoreProjectile, SourceCoreKey);
	DOREPLIFETIME(AMechanicalCoreProjectile, ProjectileHealth);
}