#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "MonsterAttributeComponent.generated.h"

class UAttributeContainer;

USTRUCT(BlueprintType)
struct FMonsterReplicatedAttribute
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, meta=(Categories="XAttrKey"))
	FGameplayTag Attribute;

	UPROPERTY(BlueprintReadOnly)
	float CurrentValue = 0.0f;

	UPROPERTY(BlueprintReadOnly)
	float MaxValue = 0.0f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FMonsterDamageApplied, AActor*, InstigatorActor,
	FGameplayTag, DamageType, float, RequestedDamage, float, AppliedDamage);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMonsterDeathEvent, AActor*, MonsterActor);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMonsterAttributesChanged);

UCLASS(ClassGroup=(Monster), meta=(BlueprintSpawnableComponent))
class ROBOT_API UMonsterAttributeComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UMonsterAttributeComponent();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Attributes")
	bool Server_InitializeAttributes(const TMap<FGameplayTag, float>& InAttributes,
		const TMap<FGameplayTag, float>& RestoredCurrentAttributes);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Monster|Damage")
	float Server_ApplyDamage(FGameplayTag DamageType, float Damage, AActor* InstigatorActor = nullptr);

	UFUNCTION(BlueprintPure, Category="Monster|Attributes")
	float GetCurrentAttribute(FGameplayTag Attribute) const;

	UFUNCTION(BlueprintPure, Category="Monster|Attributes")
	float GetMaxAttribute(FGameplayTag Attribute) const;

	UFUNCTION(BlueprintPure, Category="Monster|Damage")
	float GetAttackPower() const;

	UFUNCTION(BlueprintPure, Category="Monster|Attributes")
	bool IsDead() const { return bDead; }

	void GetCurrentAttributeSnapshot(TMap<FGameplayTag, float>& OutAttributes) const;

	UPROPERTY(BlueprintAssignable, Category="Monster|Damage")
	FMonsterDamageApplied OnDamageApplied;

	UPROPERTY(BlueprintAssignable, Category="Monster|Damage")
	FMonsterDeathEvent OnDeath;

	UPROPERTY(BlueprintAssignable, Category="Monster|Attributes")
	FMonsterAttributesChanged OnAttributesChanged;

private:
	float ApplyToAttribute(FGameplayTag Attribute, float Damage);
	void RefreshDeadState();
	void RebuildContainer();
	static bool ResolveDamageAttributeOrder(FGameplayTag DamageType, FGameplayTag& OutPrimary,
		FGameplayTag& OutSecondary);

	UFUNCTION()
	void OnRep_Attributes();

	UFUNCTION()
	void OnRep_Dead();

	UPROPERTY(ReplicatedUsing=OnRep_Attributes)
	TArray<FMonsterReplicatedAttribute> ReplicatedAttributes;

	UPROPERTY(ReplicatedUsing=OnRep_Dead)
	bool bDead = false;

	UPROPERTY(Transient)
	TObjectPtr<UAttributeContainer> AttributeContainer;

	TMap<FGameplayTag, float> CurrentAttributes;
	TMap<FGameplayTag, float> MaxAttributes;
};

