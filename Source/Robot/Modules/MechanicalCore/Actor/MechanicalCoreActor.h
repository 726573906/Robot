#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "GameFramework/Actor.h"
#include "MechanicalCoreActor.generated.h"

UENUM(BlueprintType)
enum class EMechanicalCorePresentationState : uint8
{
	Normal,
	Broken,
	Damaged
};

/** 可选的核心显式 Actor 基类；核心配置未指定 Actor 时不会生成任何显示实例。 */
UCLASS()
class ROBOT_API AMechanicalCoreActor : public AActor
{
	GENERATED_BODY()

public:
	AMechanicalCoreActor();

	void InitializeMechanicalCoreActor(const FString& InCoreKey, int32 InSlotIndex,
		float InCurrentHealth, float InMaxHealth, ECollisionChannel InCollisionChannel);
	void UpdateMechanicalCoreActor(float InCurrentHealth, float InMaxHealth, ECollisionChannel InCollisionChannel);
	bool Server_ApplyIncomingDamage(const FGameplayTagContainer& DamageTypes, float Damage,
		AActor* InstigatorActor);

	UFUNCTION(BlueprintPure, Category="MechanicalCore")
	const FString& GetMechanicalCoreKey() const { return CoreKey; }
	UFUNCTION(BlueprintPure, Category="MechanicalCore")
	float GetMechanicalCoreHealth() const { return CurrentHealth; }
	UFUNCTION(BlueprintPure, Category="MechanicalCore")
	float GetMechanicalCoreMaxHealth() const { return MaxHealth; }
	UFUNCTION(BlueprintPure, Category="MechanicalCore")
	bool IsMechanicalCoreDamaged() const { return CurrentHealth <= UE_KINDA_SMALL_NUMBER; }
	UFUNCTION(BlueprintPure, Category="MechanicalCore")
	bool IsMechanicalCoreBroken() const
	{
		return CurrentHealth > UE_KINDA_SMALL_NUMBER && CurrentHealth < MaxHealth - UE_KINDA_SMALL_NUMBER;
	}

	UFUNCTION(BlueprintNativeEvent, Category="MechanicalCore|Presentation")
	void BP_OnMechanicalCoreDamaged(float AppliedDamage, float NewHealth);
	UFUNCTION(BlueprintNativeEvent, Category="MechanicalCore|Presentation")
	void BP_OnMechanicalCoreDepleted();
	UFUNCTION(BlueprintNativeEvent, Category="MechanicalCore|Presentation")
	void BP_OnMechanicalCoreStateChanged(EMechanicalCorePresentationState State,
		float NewHealth, float InMaxHealth);

protected:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UPROPERTY(Replicated)
	FString CoreKey;
	UPROPERTY(Replicated)
	int32 SlotIndex = INDEX_NONE;
	UPROPERTY(ReplicatedUsing=OnRep_CoreHealth)
	float CurrentHealth = 0.0f;
	UPROPERTY(ReplicatedUsing=OnRep_CoreMaxHealth)
	float MaxHealth = 0.0f;

	UFUNCTION()
	void OnRep_CoreHealth(float PreviousHealth);
	UFUNCTION()
	void OnRep_CoreMaxHealth();
	void BroadcastPresentationState();
	void ApplyCollisionSettings(ECollisionChannel InCollisionChannel);
};
