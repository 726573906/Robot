
#pragma once

#include "AbilitySystemInterface.h"
#include "GameplayCueInterface.h"
#include "GameplayTagAssetInterface.h"
#include "ModularCharacter.h"
#include "Attribute/RobotAttributeSystemTypes.h"
#include "RobotCharacter.generated.h"

class AActor;
class AController;
class ARobotPlayerController;
class ARobotPlayerState;
class FLifetimeProperty;
class IRepChangedPropertyTracker;
class UAbilitySystemComponent;
class UInputComponent;
class URobotAbilitySystemComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FRobotMechanicalCoreStatesChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FRobotMechanicalCoreSelectionChanged, int32, SlotIndex);
class URobotCameraComponent;
class URobotHealthComponent;
class UObject;
struct FFrame;
struct FGameplayTag;
struct FGameplayTagContainer;
class UInputAction;
struct FInputActionValue;
class USpringArmComponent;
class UCameraComponent;
class UInputMappingContext;
class URobotGameplayAbility;

USTRUCT(BlueprintType)
struct FMechanicalCoreActorSlot
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName SocketName = NAME_None;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FTransform RelativeTransform = FTransform::Identity;
};

USTRUCT()
struct FMechanicalCoreActorSpawnData
{
	GENERATED_BODY()

	UPROPERTY()
	FSoftClassPath ActorClass;
	UPROPERTY()
	FString CoreKey;
	UPROPERTY()
	float CurrentHealth = 0.0f;
	UPROPERTY()
	float MaxHealth = 0.0f;
	UPROPERTY()
	TEnumAsByte<ECollisionChannel> CollisionChannel = ECC_GameTraceChannel2;
};

DECLARE_LOG_CATEGORY_EXTERN(LogTemplateCharacter, Log, All);

UCLASS(config=Game)
class ARobotCharacter : public AModularCharacter, public IAbilitySystemInterface, public IGameplayCueInterface, public IGameplayTagAssetInterface
{
	GENERATED_BODY()

public:
	ARobotCharacter(const FObjectInitializer& ObjectInitializer);

	ARobotPlayerState* GetRobotPlayerState() const;

	virtual void GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const override;
	virtual bool HasMatchingGameplayTag(FGameplayTag TagToCheck) const override;
	virtual bool HasAllMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const override;
	virtual bool HasAnyMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const override;
	virtual void PreInitializeComponents() override;
	virtual void PostInitializeComponents() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void OnRep_PlayerState() override;

	virtual void Reset() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker) override;
	virtual void FellOutOfWorld(const class UDamageType& dmgType) override;
	virtual bool CanJumpInternal_Implementation() const override;

protected:
	void JumpStarted();
	void JumpCompleted();
	void Move(const FInputActionValue& Value);
	void Look(const FInputActionValue& Value);
	void AttackStarted();
	void SelectPreviousMechanicalCore();
	void SelectNextMechanicalCore();

	virtual void NotifyControllerChanged() override;
	virtual void SetupPlayerInputComponent(class UInputComponent* PlayerInputComponent) override;

	virtual void OnAbilitySystemInitialized();
	virtual void OnAbilitySystemUninitialized();
	void InitializeAbilitySystemFromPlayerState();

	void OnGameplayEffectApplied(UAbilitySystemComponent* Source, const FGameplayEffectSpec& SpecApplied, FActiveGameplayEffectHandle ActiveHandle);

public:
	void DisableMovementAndCollision();
	void EnableMovementAndCollision();
	virtual UAbilitySystemComponent* GetAbilitySystemComponent() const override;
	/** 返回只负责当前 Avatar 死亡表现的健康组件。 */
	URobotHealthComponent* GetRobotHealthComponent() const { return CachedHealthComponent; }

public:
	FORCEINLINE class USpringArmComponent* GetCameraBoom() const { return CameraBoom; }
	FORCEINLINE class UCameraComponent* GetFollowCamera() const { return FollowCamera; }

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Robot|MechanicalCore")
	TArray<FMechanicalCoreActorSlot> MechanicalCoreActorSlots;
	/** 当前选中的核心显示位置；未配置时使用第一个安装槽位。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Robot|MechanicalCore", meta=(Show3DWidget))
	FTransform SelectedMechanicalCoreTransform = FTransform::Identity;
	/** 预安装核心的显示位置组，数组索引就是核心槽位。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Robot|MechanicalCore", meta=(Show3DWidget))
	TArray<FTransform> PreinstalledMechanicalCoreTransforms;

	int32 GetMechanicalCoreSlotCount() const
	{
		return FMath::Max(PreinstalledMechanicalCoreTransforms.Num(), MechanicalCoreActorSlots.Num());
	}
	void Server_RefreshMechanicalCoreActors(const TArray<FMechanicalCoreActorSpawnData>& CoreActorData);
	void Server_UpdateMechanicalCoreActors(const TArray<FMechanicalCoreActorSpawnData>& CoreActorData);
	void Server_SetSelectedMechanicalCoreSlot(int32 SlotIndex);
	bool GetSelectedMechanicalCoreLaunchTransform(FTransform& OutTransform) const;
	void Server_ClearMechanicalCoreActors();
	void Server_SetMechanicalCoreStates(const TArray<FReplicatedMechanicalCoreState>& States);
	/** 获取客户端已复制或服务器权威的核心槽位状态。 */
	UFUNCTION(BlueprintPure, Category="Robot|MechanicalCore")
	const TArray<FReplicatedMechanicalCoreState>& GetMechanicalCoreStates() const { return ReplicatedMechanicalCoreStates; }
	/** 核心配置、槽位或逐属性状态变化时广播。 */
	UPROPERTY(BlueprintAssignable, Category="Robot|MechanicalCore")
	FRobotMechanicalCoreStatesChanged OnMechanicalCoreStatesChanged;
	UPROPERTY(BlueprintAssignable, Category="Robot|MechanicalCore")
	FRobotMechanicalCoreSelectionChanged OnMechanicalCoreSelectionChanged;
	UFUNCTION(BlueprintPure, Category="Robot|MechanicalCore")
	int32 GetSelectedMechanicalCoreSlotIndex() const { return SelectedMechanicalCoreSlotIndex; }

private:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Camera, meta = (AllowPrivateAccess = "true"))
	USpringArmComponent* CameraBoom;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Camera, meta = (AllowPrivateAccess = "true"))
	UCameraComponent* FollowCamera;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputMappingContext* DefaultMappingContext;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputAction* JumpAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputAction* MoveAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputAction* LookAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Input, meta = (AllowPrivateAccess = "true"))
	UInputAction* AttackAction;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Robot|Character", Meta = (AllowPrivateAccess = "true"))
	TObjectPtr<URobotAbilitySystemComponent> AbilitySystemComponent;

	/** 当前 Avatar 已安装的死亡表现桥接组件缓存；权威状态和属性仍由 PlayerState 上的 ASC 持有。 */
	UPROPERTY(Transient)
	TObjectPtr<URobotHealthComponent> CachedHealthComponent;

	UPROPERTY(Transient)
	TArray<TObjectPtr<AActor>> SpawnedMechanicalCoreActors;
	bool bHasPreDeathCapsuleCollision = false;
	bool bHasPreDeathInputState = false;
	bool bPreDeathMoveInputIgnored = false;
	bool bPreDeathLookInputIgnored = false;
	bool bPreDeathInputWasStreamingLocked = false;
	FName PreDeathCapsuleCollisionProfile = NAME_None;
	FCollisionResponseContainer PreDeathCapsuleResponses;
	ECollisionEnabled::Type PreDeathCapsuleCollisionEnabled = ECollisionEnabled::QueryAndPhysics;
	UPROPERTY(ReplicatedUsing=OnRep_MechanicalCoreStates)
	TArray<FReplicatedMechanicalCoreState> ReplicatedMechanicalCoreStates;
	/** 当前会话选中的核心槽位，不参与存档，但由服务器复制用于统一显示位置。 */
	UPROPERTY(ReplicatedUsing=OnRep_SelectedMechanicalCoreSlotIndex)
	int32 SelectedMechanicalCoreSlotIndex = INDEX_NONE;
	UFUNCTION()
	void OnRep_MechanicalCoreStates();
	UFUNCTION()
	void OnRep_SelectedMechanicalCoreSlotIndex();
	void ResetMechanicalCoreSelection();
	void ApplyMechanicalCoreActorTransforms();

public:
	/** 获取射击起始位置（枪口或摄像机位置）。 */
	UFUNCTION(BlueprintPure)
	FVector GetShootStartLocation() const;

	/** 获取当前射击方向。 */
	UFUNCTION(BlueprintPure)
	FVector GetShootDirection() const;

};
