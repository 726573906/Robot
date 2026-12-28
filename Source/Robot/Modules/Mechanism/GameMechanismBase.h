#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "GameFramework/Actor.h"
#include "MechanismTypes.h"
#include "GameMechanismBase.generated.h"

class APawn;
class UBoxComponent;
class UChildActorComponent;
class UPrimitiveComponent;
class AProjectileBase;

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismBase : public AActor
{
	GENERATED_BODY()

public:
	AGameMechanismBase();

	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Replicated, Category="Mechanism")
	FString MechanismId;

	UPROPERTY(ReplicatedUsing=OnRep_MechanismState, BlueprintReadOnly, Category="Mechanism")
	EGameMechanismState MechanismState = EGameMechanismState::Closed;

	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Mechanism")
	bool bPersistState = true;

	UPROPERTY(BlueprintAssignable, Category="Mechanism")
	FOnGameMechanismStateChanged OnMechanismStateChanged;

	UFUNCTION(BlueprintPure, Category="Mechanism")
	FString GetMechanismId() const { return MechanismId; }

	UFUNCTION(BlueprintPure, Category="Mechanism")
	EGameMechanismState GetMechanismState() const { return MechanismState; }

	UFUNCTION(BlueprintPure, Category="Mechanism")
	bool IsMechanismOpen() const { return MechanismState == EGameMechanismState::Open; }

	UFUNCTION(BlueprintCallable, Category="Mechanism")
	void Server_SetMechanismState(EGameMechanismState NewState);

	UFUNCTION(BlueprintCallable, Category="Mechanism")
	void SetStatePersistenceEnabled(bool bEnabled);

	/** 由世界存档子系统调用，不会再次触发保存。 */
	void ApplyLoadedMechanismState(EGameMechanismState NewState);

	UFUNCTION(BlueprintNativeEvent, Category="Mechanism|Presentation")
	void BP_OnMechanismStateChanged(EGameMechanismState NewState);

	UFUNCTION(BlueprintPure, Category="Mechanism")
	bool Server_IsPawnInRange(const APawn* Pawn) const;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Mechanism|Components")
	TObjectPtr<UBoxComponent> TriggerComponent;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|Interaction")
	FVector TriggerExtent = FVector(100.0f, 100.0f, 100.0f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|Interaction")
	float InteractionRange = 300.0f;

	virtual void HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp);
	virtual void HandleTriggerEndOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp);
	virtual void HandleMechanismStateChanged(EGameMechanismState NewState);
	virtual bool CanTriggerMechanism() const;
	void SetTriggerEnabled(bool bEnabled);
	void OpenMechanism();
	void CloseMechanism();
	void SetMechanismStateInternal(EGameMechanismState NewState, bool bPersist);

private:
	UFUNCTION()
	void OnTriggerBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	UFUNCTION()
	void OnTriggerEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex);

	UFUNCTION()
	void OnRep_MechanismState(EGameMechanismState PreviousState);

	FString ResolveMechanismId() const;
	void BroadcastMechanismStateChanged(EGameMechanismState NewState);
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismCollisionObject : public AActor
{
	GENERATED_BODY()

public:
	AGameMechanismCollisionObject();

	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Replicated, Category="Mechanism|CollisionObject")
	FString CollisionObjectId;

	UFUNCTION(BlueprintPure, Category="Mechanism|CollisionObject")
	bool MatchesCollisionObjectId(const FString& ExpectedId) const;

	void Server_Consume();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;

private:
	UPROPERTY(VisibleAnywhere, Category="Mechanism|CollisionObject")
	TObjectPtr<UBoxComponent> CollisionComponent;
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismSkill : public AGameMechanismBase
{
	GENERATED_BODY()

public:
	AGameMechanismSkill();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|Skill", meta=(Categories="DamageType"))
	FGameplayTag Type;

protected:
	virtual void HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp) override;
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismStonePile : public AGameMechanismBase
{
	GENERATED_BODY()

public:
	AGameMechanismStonePile();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|StonePile", meta=(ClampMin="1"))
	int32 OverlapCount = 1;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="Mechanism|StonePile")
	int32 RemainingOverlapCount = 1;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;
	virtual void HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp) override;
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismIdCollision : public AGameMechanismBase
{
	GENERATED_BODY()

public:
	AGameMechanismIdCollision();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|CollisionObject")
	FString RequiredCollisionObjectId;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|CollisionObject", meta=(ClampMin="0.1"))
	float ActivationDelaySeconds = 3.0f;

protected:
	virtual void HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp) override;

private:
	FTimerHandle ActivationTimer;
	TWeakObjectPtr<AGameMechanismCollisionObject> PendingCollisionObject;
	void CompleteDelayedActivation();
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismStateNumber : public AGameMechanismBase
{
	GENERATED_BODY()

public:
	AGameMechanismStateNumber();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|StateNumber", meta=(ClampMin="0", ClampMax="3"))
	int32 OpenNumber = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|StateNumber", meta=(ClampMin="0", ClampMax="3"))
	int32 DefaultNumber = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category="Mechanism|StateNumber")
	int32 CurrentNumber = 0;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	virtual void BeginPlay() override;
	virtual void HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp) override;
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismMeditation : public AGameMechanismBase
{
	GENERATED_BODY()

public:
	AGameMechanismMeditation();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|Meditation", meta=(ClampMin="0.1"))
	float MeditationSeconds = 5.0f;

protected:
	virtual void HandleTriggerBeginOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp) override;
	virtual void HandleTriggerEndOverlap(AActor* OtherActor, UPrimitiveComponent* OtherComp) override;

private:
	TWeakObjectPtr<APawn> MeditatingPawn;
	FTimerHandle MeditationTimer;
	void CompleteMeditation();
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismPassword : public AGameMechanismBase
{
	GENERATED_BODY()

public:
	AGameMechanismPassword();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Mechanism|Password")
	TArray<int32> PasswordDigits;

	UFUNCTION(BlueprintCallable, Category="Mechanism|Password")
	bool Server_SubmitPassword(APawn* RequestingPawn, const TArray<int32>& InputDigits);
};

UCLASS(Blueprintable)
class ROBOT_API AGameMechanismCombination : public AGameMechanismBase
{
	GENERATED_BODY()

public:
	AGameMechanismCombination();

	UFUNCTION(BlueprintCallable, Category="Mechanism|Combination")
	void RefreshCombinationState();

protected:
	virtual void BeginPlay() override;

private:
	UPROPERTY()
	TArray<TObjectPtr<UChildActorComponent>> ChildActorComponents;

	UFUNCTION()
	void HandleChildMechanismStateChanged(AGameMechanismBase* Child, EGameMechanismState NewState);

	void BindChildMechanisms();
};