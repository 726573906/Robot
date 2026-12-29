// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotGameplayAbility.h"

#include "AbilitySkillFunctionLibrary.h"
#include "AbilitySystemComponent.h"
#include "Actor/ProjectileBase.h"
#include "Robot/Modules/MechanicalCore/Actor/MechanicalCoreProjectile.h"
#include "Robot/Core/Character/RobotCharacter.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"

URobotGameplayAbility::URobotGameplayAbility(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ReplicationPolicy = EGameplayAbilityReplicationPolicy::ReplicateYes;
	NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly; // 技能逻辑和弹体只由服务器执行
	NetSecurityPolicy = EGameplayAbilityNetSecurityPolicy::ClientOrServer;

	// 默认设置为实例化，以便每发子弹独立
	InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;
}

void URobotGameplayAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo, const FGameplayEventData* TriggerEventData)
{
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
		return;
	}
	// 获取角色
	ARobotCharacter* Character = Cast<ARobotCharacter>(ActorInfo->AvatarActor);
	if (!Character)
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}

	// 获取射击参数
	const FVector StartLocation = Character->GetShootStartLocation();
	const FVector Direction = Character->GetShootDirection();

	// ServerOnly 技能只允许权威端创建弹体；客户端通过 Actor/Movement 复制接收同一个实例。
	if (ActorInfo->AbilitySystemComponent->GetOwnerRole() == ROLE_Authority)
	{
		Server_SpawnRealProjectile(StartLocation, Direction);
	}

	// 技能立即结束（对于单发子弹）
	EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
}

FGameplayTag URobotGameplayAbility::GetTag() const
{
	const FGameplayTagContainer& AssetTags = GetAssetTags();
	return AssetTags.IsEmpty() ? FGameplayTag() : AssetTags.First();
}

void URobotGameplayAbility::Server_SpawnRealProjectile(const FVector& StartLocation, const FVector& Direction)
{
	URobotAbilitySystemComponent* RobotASC = Cast<URobotAbilitySystemComponent>(
		GetAbilitySystemComponentFromActorInfo());
	if (!GetWorld() || GetAvatarActorFromActorInfo() == nullptr
		|| GetAvatarActorFromActorInfo()->GetLocalRole() != ROLE_Authority
		|| !RobotASC || !RobotASC->CanPerformGameplayActions()
		|| StartLocation.ContainsNaN() || Direction.ContainsNaN()
		|| Direction.IsNearlyZero() || !Direction.IsNormalized())
	{
		return;
	}
	const AActor* Avatar = GetAvatarActorFromActorInfo();
	const ARobotCharacter* Character = Cast<ARobotCharacter>(Avatar);
	if (!IsValid(Avatar) || !Character
		|| FVector::DistSquared(StartLocation, Avatar->GetActorLocation()) > FMath::Square(500.0f))
	{
		return;
	}
	// 核心配置可以覆盖技能默认子弹；未配置时沿用技能的 ProjectileClass。
	FMechanicalCoreProjectileConfig CoreProjectileConfig;
	FString CoreKey;
	const bool bHasCoreProjectile = RobotASC->GetSelectedMechanicalCoreProjectileConfig(
		CoreProjectileConfig, CoreKey);
	FVector ProjectileStartLocation = StartLocation;
	FVector ProjectileDirection = Direction;
	if (bHasCoreProjectile)
	{
		FTransform CoreLaunchTransform;
		if (!Character->GetSelectedMechanicalCoreLaunchTransform(CoreLaunchTransform))
		{
			return;
		}
		ProjectileStartLocation = CoreLaunchTransform.GetLocation();
		ProjectileDirection = CoreLaunchTransform.GetUnitAxis(EAxis::X).GetSafeNormal();
	}
	if (ProjectileStartLocation.ContainsNaN() || ProjectileDirection.ContainsNaN()
		|| ProjectileDirection.IsNearlyZero() || !ProjectileDirection.IsNormalized()
		|| FVector::DistSquared(ProjectileStartLocation, Avatar->GetActorLocation()) > FMath::Square(500.0f))
	{
		return;
	}
	const TSubclassOf<AProjectileBase> ProjectileClass = bHasCoreProjectile
		? CoreProjectileConfig.ProjectileClass : SkillData.ProjectileClass;
	// 延迟生成允许在 BeginPlay/首次复制前写入速度与伤害快照。
	if (ProjectileClass)
	{
		const FTransform SpawnTransform(ProjectileDirection.Rotation(), ProjectileStartLocation);
		AProjectileBase* RealProjectile = GetWorld()->SpawnActorDeferred<AProjectileBase>(
			ProjectileClass, SpawnTransform, GetAvatarActorFromActorInfo(),
			Cast<APawn>(GetAvatarActorFromActorInfo()), ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (RealProjectile)
		{
			FGameplayTagContainer DamageTypes = SkillData.DamageTypes;
			FGameplayTagContainer CoreTypes;
			RobotASC->GetMechanicalCoreDamageTypes(GetClass(), CoreTypes);
			DamageTypes.AppendTags(CoreTypes);
			const float Damage = RobotASC->GetFinalDamage()
				* RobotASC->GetTemperatureOutputCoefficient();
			if (bHasCoreProjectile)
			{
				if (AMechanicalCoreProjectile* CoreProjectile = Cast<AMechanicalCoreProjectile>(RealProjectile))
				{
					CoreProjectile->InitializeMechanicalCoreProjectile(CoreKey, CoreProjectileConfig, Damage);
					CoreProjectile->SetDamageSnapshot(DamageTypes,
						Damage * FMath::Max(0.0f, CoreProjectileConfig.DamageMultiplier));
				}
				else
				{
					RealProjectile->SetDamageSnapshot(DamageTypes, Damage);
				}
			}
			else
			{
				RealProjectile->SetDamageSnapshot(DamageTypes, Damage);
			}
			RealProjectile->SetVelocity(ProjectileDirection);
			RealProjectile->FinishSpawning(SpawnTransform);
			RealProjectile->ForceNetUpdate();
			// 本次攻击的伤害和能耗都使用攻击前温度；核心温度变化影响后续攻击。
			RobotASC->Server_AddTemperature(SkillData.TemperatureDelta
				+ RobotASC->GetMechanicalCoreAttackTemperatureDelta(GetClass()));
		}
	}
}

bool URobotGameplayAbility::CheckCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!ActorInfo)
	{
		return true; // 无 ActorInfo 则认为可用
	}
	if (UAbilitySystemComponent* AbilitySystem = ActorInfo->AbilitySystemComponent.Get())
	{
		// 检查冷却标签是否还在冷却中
		bool bSucceeded = false;
		return !UAbilitySkillFunctionLibrary::IsOnCooldown(AbilitySystem, GetTag(), bSucceeded) && bSucceeded;
	}
	return true;
}

void URobotGameplayAbility::ApplyCooldown(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) const
{
	if (!ActorInfo)
	{
		return;
	}
	if (SkillData.SkillCD == 0)
	{
		return;
	}
	if (UAbilitySystemComponent* AbilitySystem = ActorInfo->AbilitySystemComponent.Get())
	{
		// 只有服务器才设置冷却结束时间（避免客户端擅自修改）
		if (AbilitySystem->GetOwnerRole() != ROLE_Authority)
		{
			return;
		}
		// 计算结束时间：当前世界时间 + 外部传入的冷却时长
		const double CurrentTime = GetWorld()->GetTimeSeconds();
		const double EndTime = CurrentTime + SkillData.SkillCD;

		// 存储到自定义 ASC 的 Map 中（会自动复制到客户端）
		UAbilitySkillFunctionLibrary::ServerSetCooldownEndTime(AbilitySystem, GetTag(), EndTime);
	}
}

bool URobotGameplayAbility::CheckCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, FGameplayTagContainer* OptionalRelevantTags) const
{
	if (!ActorInfo) return false;
	if (UAbilitySystemComponent* AbilitySystem = ActorInfo->AbilitySystemComponent.Get())
	{
		if (URobotAbilitySystemComponent* RobotASC = Cast<URobotAbilitySystemComponent>(AbilitySystem))
		{
			if (!RobotASC->CanPerformGameplayActions()
				|| !RobotASC->CanActivateMechanicalCoreAbility(GetClass())) return false;
			const float Cost = (SkillData.SkillCost
				+ RobotASC->GetMechanicalCoreSkillEnergyCost(GetClass()))
				* RobotASC->GetTemperatureOutputCoefficient();
			bool bEnergyReadSucceeded = false;
			const float TotalEnergyCapacity = UAbilitySkillFunctionLibrary::GetTotalEnergyCapacity(AbilitySystem, bEnergyReadSucceeded);
			return FMath::IsFinite(Cost) && Cost >= 0.0f && bEnergyReadSucceeded
				&& TotalEnergyCapacity > Cost;
		}
		return false;
	}
	return false;
}

void URobotGameplayAbility::ApplyCost(const FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo) const
{
	if (UAbilitySystemComponent* AbilitySystem = ActorInfo->AbilitySystemComponent.Get())
	{
		// 只有服务器才设置技能消耗（避免客户端擅自修改）
		if (AbilitySystem->GetOwnerRole() != ROLE_Authority)
		{
			return;
		}
		bool bReadSucceeded = false;
		float TotalEnergyCapacity = UAbilitySkillFunctionLibrary::GetTotalEnergyCapacity(AbilitySystem, bReadSucceeded);
		if (!bReadSucceeded)
		{
			return;
		}
		float Cost = SkillData.SkillCost;
		if (URobotAbilitySystemComponent* RobotASC = Cast<URobotAbilitySystemComponent>(AbilitySystem))
		{
			if (!RobotASC->CanPerformGameplayActions()) return;
			Cost += RobotASC->GetMechanicalCoreSkillEnergyCost(GetClass());
			Cost *= RobotASC->GetTemperatureOutputCoefficient();
		}
		TotalEnergyCapacity -= Cost;
		if (TotalEnergyCapacity < 0)
		{
			TotalEnergyCapacity = 0;
		}
		UAbilitySkillFunctionLibrary::ServerSetTotalEnergyCapacity(AbilitySystem, TotalEnergyCapacity);
	}
}
