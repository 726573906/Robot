#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemInterface.h"
#include "GameFramework/Character.h"
#include "GenericTeamAgentInterface.h"
#include "MonsterTypes.h"
#include "MonsterCharacter.generated.h"

class UMonsterAttributeComponent;
class UMonsterRuntimeComponent;
class UAbilitySystemComponent;
class UAnimInstance;
class UAnimMontage;
class USkeletalMesh;
class AMonsterCharacter;
class UTreasureChestComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FMonsterAttackPresentation, AActor*, TargetActor,
	FGameplayTag, AttackEventTag);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMonsterDied, AMonsterCharacter*, Monster);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_SixParams(FMonsterRewardRequested, AMonsterCharacter*, Monster,
	AActor*, Killer, FName, RewardId, FString, ItemId, int64, ItemCount, int32, Experience);

UCLASS()
class ROBOT_API AMonsterCharacter : public ACharacter, public IAbilitySystemInterface,
	public IGenericTeamAgentInterface
{
	GENERATED_BODY()

public:
	AMonsterCharacter(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual float TakeDamage(float DamageAmount, const FDamageEvent& DamageEvent,
		AController* EventInstigator, AActor* DamageCauser) override;
	virtual FGenericTeamId GetGenericTeamId() const override;
	virtual ETeamAttitude::Type GetTeamAttitudeTowards(const AActor& Other) const override;
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;

	bool Server_InitializeMonster(FName InSpawnId, const FMonsterDefinition& InDefinition,
		const TArray<FVector>& PatrolPoints, const FVector& AnchorLocation,
		const TMap<FGameplayTag, float>& RestoredAttributes = TMap<FGameplayTag, float>());

	void Server_ApplyAttackToTarget(AActor* Target);
	void Server_BeginAttackPresentation();
	bool Server_PlayPresentationMontage(UAnimMontage* Montage);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Damage")
	float Server_ApplyMonsterDamage(FGameplayTag DamageType, float Damage, AActor* InstigatorActor = nullptr);

	UFUNCTION(BlueprintPure, Category="Monster")
	FName GetMonsterId() const { return MonsterId; }

	UFUNCTION(BlueprintPure, Category="Monster")
	FName GetSpawnId() const { return SpawnId; }

	UMonsterAttributeComponent* GetMonsterAttributes() const { return AttributeComponent; }
	UMonsterRuntimeComponent* GetMonsterRuntime() const { return RuntimeComponent; }
	const FMonsterDefinition& GetMonsterDefinition() const { return Definition; }

	UPROPERTY(BlueprintAssignable, Category="Monster|Combat")
	FMonsterAttackPresentation OnAttackPresentation;

	UPROPERTY(BlueprintAssignable, Category="Monster|Combat")
	FMonsterDied OnMonsterDied;

	/** 兼容旧奖励服务的事件；奖励物品现在写入尸体宝箱，不在死亡时自动发放。 */
	UPROPERTY(BlueprintAssignable, Category="Monster|Reward")
	FMonsterRewardRequested OnRewardRequested;

	/** 服务器死亡时创建/初始化尸体奖励宝箱；奖励内容由玩家后续通过宝箱接口拾取。 */
	bool Server_InitializeRewardChest(const FString& RewardChestId);

	UTreasureChestComponent* GetRewardChestComponent() const { return RewardChestComponent; }

private:
	UFUNCTION()
	void HandleDamageApplied(AActor* InstigatorActor, FGameplayTag DamageType,
		float RequestedDamage, float AppliedDamage);

	UFUNCTION()
	void HandleDeath(AActor* MonsterActor);

	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_PlayAttackPresentation(UAnimMontage* Montage, AActor* TargetActor,
		FGameplayTag AttackEventTag);

	UFUNCTION(NetMulticast, Reliable)
	void Multicast_PlayDeathPresentation(UAnimMontage* Montage);

	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_PlayMontage(UAnimMontage* Montage);

	UFUNCTION()
	void OnRep_Presentation();

	void ApplyPresentation();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Monster", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UMonsterAttributeComponent> AttributeComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Monster", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UMonsterRuntimeComponent> RuntimeComponent;

	/** Lightweight GAS target adapter. Monster attributes remain owned by MonsterAttributeComponent. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Monster", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UAbilitySystemComponent> AbilitySystemComponent;

	/** 怪物死亡后才激活的奖励容器；BeginPlay 阶段没有 UniqueId，不会注册为宝箱。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Monster|Reward", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UTreasureChestComponent> RewardChestComponent;

	UPROPERTY(Replicated)
	FName SpawnId = NAME_None;

	UPROPERTY(Replicated)
	FName MonsterId = NAME_None;

	/** Replicated because the server-only definition is not sent to clients. */
	UPROPERTY(Replicated)
	uint8 ReplicatedTeamId = 255;

	UPROPERTY(ReplicatedUsing=OnRep_Presentation)
	TObjectPtr<USkeletalMesh> PresentationMesh;

	UPROPERTY(ReplicatedUsing=OnRep_Presentation)
	TSubclassOf<UAnimInstance> PresentationAnimClass;

	UPROPERTY(ReplicatedUsing=OnRep_Presentation)
	float PresentationMeshScale = 1.0f;

	FMonsterDefinition Definition;
	TWeakObjectPtr<AActor> LastDamageInstigator;
	bool bDeathHandled = false;
};

