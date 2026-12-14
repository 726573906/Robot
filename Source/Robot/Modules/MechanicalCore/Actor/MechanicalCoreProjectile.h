#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/Character/AbilitySystem/Actor/ProjectileBase.h"
#include "Robot/Modules/MechanicalCore/Cfgs/MechanicalCoreConfig.h"
#include "MechanicalCoreProjectile.generated.h"

class AMechanicalCoreActor;

UENUM(BlueprintType)
enum class EMechanicalCoreProjectileDestroyReason : uint8
{
	LifeExpired,
	HitDamageTarget,
	HitCoreTarget,
	HitCoreProjectile,
	HitDestroyTarget,
	HealthDepleted,
	Explicit
};

/** 核心攻击子弹：服务器 Overlap 判定，支持核心子弹互相扣血和核心目标扣血。 */
UCLASS()
class ROBOT_API AMechanicalCoreProjectile : public AProjectileBase
{
	GENERATED_BODY()

public:
	AMechanicalCoreProjectile();

	void InitializeMechanicalCoreProjectile(const FString& InCoreKey,
		const FMechanicalCoreProjectileConfig& InConfig, float InDamage);
	bool ApplyProjectileCollisionDamage(float Damage,
		EMechanicalCoreProjectileDestroyReason DestroyReason = EMechanicalCoreProjectileDestroyReason::HealthDepleted);

	UFUNCTION(BlueprintPure, Category="MechanicalCore|Projectile")
	float GetProjectileHealth() const { return ProjectileHealth; }
	UFUNCTION(BlueprintPure, Category="MechanicalCore|Projectile")
	const FString& GetSourceCoreKey() const { return SourceCoreKey; }
	UFUNCTION(BlueprintNativeEvent, Category="MechanicalCore|Projectile|Presentation")
	void BP_OnMechanicalCoreProjectileDestroyed(EMechanicalCoreProjectileDestroyReason Reason);

protected:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void HandleLifeTimerExpired() override;
	virtual void HandleOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep,
		const FHitResult& SweepResult) override;

private:
	UPROPERTY(Replicated)
	FString SourceCoreKey;
	UPROPERTY(ReplicatedUsing=OnRep_ProjectileHealth)
	float ProjectileHealth = 1.0f;
	FMechanicalCoreProjectileConfig ProjectileConfig;
	bool bDestroyEventSent = false;

	UFUNCTION()
	void OnRep_ProjectileHealth();
	UFUNCTION(NetMulticast, Reliable)
	void Multicast_OnMechanicalCoreProjectileDestroyed(EMechanicalCoreProjectileDestroyReason Reason);
	void DestroyWithReason(EMechanicalCoreProjectileDestroyReason Reason);
};
