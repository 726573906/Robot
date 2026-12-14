
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Components/SphereComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemTypes.h"
#include "ProjectileBase.generated.h"

UCLASS()
class ROBOT_API AProjectileBase : public AActor
{
	GENERATED_BODY()

public:
	AProjectileBase();
	void SetVelocity(const FVector& InVelocity);
	void SetDamageSnapshot(const FGameplayTagContainer& InDamageTypes, float InDamage);

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	USphereComponent* CollisionComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	UProjectileMovementComponent* MovementComponent;

	UPROPERTY(EditDefaultsOnly, Category = "Projectile")
	float Speed = 3000.0f;

	UPROPERTY(EditDefaultsOnly, Category = "Projectile")
	float MaxLifeTime = 5.0f;

	FTimerHandle LifeTimerHandle;

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	UFUNCTION()
	void OnLifeTimerExpired();
	virtual void HandleLifeTimerExpired();

	UFUNCTION()
	void OnOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
	virtual void HandleOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	UPROPERTY(Transient)
	FGameplayTagContainer DamageTypesSnapshot;
	UPROPERTY(Transient)
	float DamageSnapshot = 0.0f;

public:
	FORCEINLINE USphereComponent* GetCollisionComponent() const { return CollisionComponent; }

	FORCEINLINE UProjectileMovementComponent* GetMovementComponent() const { return MovementComponent; }
	FORCEINLINE float GetDamageSnapshot() const { return DamageSnapshot; }
	FORCEINLINE const FGameplayTagContainer& GetDamageTypesSnapshot() const { return DamageTypesSnapshot; }
};
