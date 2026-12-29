// Fill out your copyright notice in the Description page of Project Settings.


#include "ProjectileBase.h"

#include "AbilitySystemComponent.h"
#include "AbilitySystemInterface.h"
#include "Kismet/GameplayStatics.h"
#include "Robot/RobotGameplayTags.h"
#include "Robot/Core/Character/Attribute/AttributeContainerFunctionLibrary.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Modules/Monster/MonsterCharacter.h"


// Sets default values
AProjectileBase::AProjectileBase()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	SetReplicateMovement(true);

	// 碰撞体（默认忽略所有通道，由派生类或蓝图设置）
	CollisionComponent = CreateDefaultSubobject<USphereComponent>(TEXT("CollisionComponent"));
	CollisionComponent->InitSphereRadius(10.0f);
	CollisionComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	CollisionComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	CollisionComponent->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Overlap);
	CollisionComponent->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Overlap);
	CollisionComponent->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	CollisionComponent->SetGenerateOverlapEvents(true); // 必须启用
	RootComponent = CollisionComponent;
	// 移动组件
	MovementComponent = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("MovementComponent"));
	MovementComponent->InitialSpeed = Speed;
	MovementComponent->MaxSpeed = Speed;
	MovementComponent->bRotationFollowsVelocity = true;
	MovementComponent->ProjectileGravityScale = 0.0f;
	MovementComponent->SetUpdatedComponent(CollisionComponent);
}

// Called when the game starts or when spawned
void AProjectileBase::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		// 命中、伤害和销毁均由服务器裁决，销毁结果通过 Actor 复制同步。
		CollisionComponent->OnComponentBeginOverlap.AddDynamic(this, &AProjectileBase::OnOverlap);
		GetWorldTimerManager().SetTimer(LifeTimerHandle, this, &AProjectileBase::OnLifeTimerExpired, MaxLifeTime, false);
	}
	else
	{
		// 客户端只播放服务器复制的运动，不参与碰撞判定。
		CollisionComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		CollisionComponent->SetGenerateOverlapEvents(false);
	}
}

void AProjectileBase::SetVelocity(const FVector& InVelocity)
{
	MovementComponent->Velocity = InVelocity * Speed;
}

void AProjectileBase::SetDamageSnapshot(const FGameplayTagContainer& InDamageTypes, const float InDamage)
{
	if (!HasAuthority()) return;
	DamageTypesSnapshot.Reset();
	for (const FGameplayTag& DamageType : InDamageTypes)
	{
		if (RobotDamageTags::IsRobotAttributeDamageType(DamageType)) DamageTypesSnapshot.AddTag(DamageType);
	}
	DamageSnapshot = FMath::IsFinite(InDamage) ? FMath::Max(0.0f, InDamage) : 0.0f;
}

// Called every frame
void AProjectileBase::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
}

void AProjectileBase::OnLifeTimerExpired()
{
	HandleLifeTimerExpired();
}

void AProjectileBase::HandleLifeTimerExpired()
{
	Destroy();
}

void AProjectileBase::OnOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	HandleOverlap(OverlappedComponent, OtherActor, OtherComp, OtherBodyIndex, bFromSweep, SweepResult);
}

void AProjectileBase::HandleOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	// 忽略自身和子弹拥有者
	if (OtherActor == GetInstigator() || OtherActor == GetOwner())
	{
		return;
	}
	// 只在服务器上执行伤害逻辑
	if (!HasAuthority())
	{
		return;
	}

	if (ABaseBuilding* Building = Cast<ABaseBuilding>(OtherActor))
	{
		// 建筑暂无护甲/温度/伤害类型算法，与 GAS 目标共用服务器发射时的最终伤害快照；
		// 建筑子类可通过 ModifyIncomingDamage 扩展后续确定的抗性规则。
		const float RawBuildingDamage = DamageSnapshot;
		if (FMath::IsFinite(RawBuildingDamage) && RawBuildingDamage > 0.0f)
		{
			const FVector ShotDirection = MovementComponent ? MovementComponent->Velocity.GetSafeNormal() : FVector::ZeroVector;
			UGameplayStatics::ApplyPointDamage(Building, RawBuildingDamage, ShotDirection, SweepResult,
				GetInstigatorController(), this, nullptr);
		}
		Destroy();
		return;
	}

	// 怪物使用独立属性容器，不持有玩家 ASC；仍复用投射物服务器伤害快照。
	if (AMonsterCharacter* Monster = Cast<AMonsterCharacter>(OtherActor))
	{
		if (!DamageTypesSnapshot.IsEmpty() && DamageSnapshot > 0.0f)
		{
			for (const FGameplayTag& Type : DamageTypesSnapshot)
			{
				Monster->Server_ApplyMonsterDamage(Type, DamageSnapshot, GetInstigator());
			}
		}
		Destroy();
		return;
	}

	// 检查普通目标是否拥有 AbilitySystemComponent。
	IAbilitySystemInterface* ASI = Cast<IAbilitySystemInterface>(OtherActor);
	UAbilitySystemComponent* TargetASC = ASI ? ASI->GetAbilitySystemComponent() : nullptr;
	if (!TargetASC)
	{
		Destroy();
		return;
	}
	if (TargetASC->HasMatchingGameplayTag(TAG_Gameplay_DamageImmunity))
	{
		Destroy();
		return;
	}

	// 投射物直接调用目标权威 ASC，伤害类型和功率均来自服务器生成时的快照。
	if (URobotAbilitySystemComponent* TargetRobotASC = Cast<URobotAbilitySystemComponent>(TargetASC);
		TargetRobotASC && !DamageTypesSnapshot.IsEmpty() && DamageSnapshot > 0.0f)
	{
		for (const FGameplayTag& Type : DamageTypesSnapshot)
		{
			TargetRobotASC->Server_ApplyDamage(Type, DamageSnapshot, GetInstigator());
		}
		UAttributeContainerFunctionLibrary::StartHitEffect(TargetASC);
		Destroy();
		return;
	}

	// 命中后销毁子弹（可根据需要延迟）
	Destroy();
}
