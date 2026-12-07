#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Robot/Modules/Chest/Data/TreasureChestData.h"
#include "Robot/Modules/RandomEventBox/Cfgs/RandomEventBoxConfig.h"
#include "RandomEventDropActor.generated.h"

class UProjectileMovementComponent;
class USphereComponent;
class UTreasureChestComponent;

/** 随机事件盒子生成的唯一通用掉落物基类。奖励交互复用共享宝箱接口。 */
UCLASS(Blueprintable)
class ROBOT_API ARandomEventDropActor : public AActor
{
	GENERATED_BODY()

public:
	ARandomEventDropActor();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void Server_InitializeDrop(const FString& InDropId, const FTreasureChestData& InitialRewardData,
		const FRandomEventBoxConfig& Config, const FTransform& StartTransform, bool bRestoreAsLanded);

	/** 服务器开始缩小消失；宝箱存档由随机事件子系统在调用前清理。 */
	void Server_BeginExpireShrink(float DurationSeconds = 0.75f);

	UFUNCTION(BlueprintPure, Category="RandomEventBox|Drop")
	UTreasureChestComponent* GetRewardChest() const { return RewardChest; }

	UFUNCTION(BlueprintPure, Category="RandomEventBox|Drop")
	FString GetDropId() const { return DropId; }

	UFUNCTION(BlueprintPure, Category="RandomEventBox|Drop")
	bool IsLanded() const { return bLanded; }

	UFUNCTION(BlueprintPure, Category="RandomEventBox|Drop")
	bool IsExpiring() const { return bExpiring; }

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="RandomEventBox|Drop")
	TObjectPtr<USphereComponent> CollisionRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="RandomEventBox|Drop")
	TObjectPtr<UTreasureChestComponent> RewardChest;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="RandomEventBox|Drop")
	TObjectPtr<UProjectileMovementComponent> ProjectileMovement;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="RandomEventBox|Drop")
	FString DropId;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="RandomEventBox|Damage", meta=(Categories="DamageType"))
	FGameplayTag DamageType;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="RandomEventBox|Damage")
	float DamageValue = 10.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="RandomEventBox|Damage")
	float KnockbackHorizontal = 500.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="RandomEventBox|Damage")
	float KnockbackVertical = 250.0f;

	/** 掉落物砸到玩家后的蓝图表现接口。 */
	UFUNCTION(BlueprintImplementableEvent, Category="RandomEventBox|Presentation")
	void BP_OnDropImpact(AActor* TargetActor, float AppliedDamage, FGameplayTag InDamageType);

	/** 掉落物缩小消失开始时的蓝图表现接口。 */
	UFUNCTION(BlueprintImplementableEvent, Category="RandomEventBox|Presentation")
	void BP_OnDropExpireShrinkStarted(float DurationSeconds);

protected:
	UFUNCTION()
	void HandleComponentHit(UPrimitiveComponent* HitComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, FVector NormalImpulse, const FHitResult& Hit);

	UFUNCTION()
	void HandleProjectileStopped(const FHitResult& ImpactResult);

	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_DropImpact(AActor* TargetActor, float AppliedDamage, FGameplayTag InDamageType);

	UFUNCTION(NetMulticast, Reliable)
	void Multicast_BeginExpireShrink(float DurationSeconds);

private:
	void ApplyDropImpact(AActor* TargetActor);

	bool bInitialized = false;
	bool bLanded = false;
	bool bExpiring = false;
	float ExpireDurationSeconds = 0.75f;
	double ExpireStartWorldTime = 0.0;
	FVector ExpireOriginalScale = FVector::OneVector;
	TSet<TWeakObjectPtr<AActor>> ImpactedPlayers;
};
