// Copyright Epic Games, Inc. All Rights Reserved.

#include "RobotCharacter.h"
#include "Engine/LocalPlayer.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/Controller.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputCoreTypes.h"
#include "InputActionValue.h"
#include "AbilitySystem/RobotAbilitySystemComponent.h"
#include "AbilitySystem/RobotGameplayAbility.h"
#include "Attribute/Tags/RobotDamageTags.h"
#include "Components/RobotHealthComponent.h"
#include "Robot/RobotGameplayTags.h"
#include "Robot/RobotLogChannels.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/MechanicalCore/Actor/MechanicalCoreActor.h"
#include "Net/UnrealNetwork.h"

DEFINE_LOG_CATEGORY(LogTemplateCharacter);

//////////////////////////////////////////////////////////////////////////
// ARobotCharacter

ARobotCharacter::ARobotCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);

	// Don't rotate when the controller rotates. Let that just affect the camera.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// Configure character movement
	GetCharacterMovement()->bOrientRotationToMovement = true; // Character moves in the direction of input...	
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 500.0f, 0.0f); // ...at this rotation rate

	// Note: For faster iteration times these variables, and many more, can be tweaked in the Character Blueprint
	// instead of recompiling to adjust them
	GetCharacterMovement()->JumpZVelocity = 700.f;
	GetCharacterMovement()->AirControl = 0.35f;
	GetCharacterMovement()->MaxWalkSpeed = 500.f;
	GetCharacterMovement()->MinAnalogWalkSpeed = 20.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2000.f;
	GetCharacterMovement()->BrakingDecelerationFalling = 1500.0f;
	CachedHealthComponent = nullptr;

	// Create a camera boom (pulls in towards the player if there is a collision)
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 260.0f; // The camera follows at this distance behind the character	
	CameraBoom->bUsePawnControlRotation = true; // Rotate the arm based on the controller

	// Create a follow camera
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName); // Attach the camera to the end of the boom and let the boom adjust to match the controller orientation
	FollowCamera->bUsePawnControlRotation = false; // Camera does not rotate relative to arm

	FMechanicalCoreActorSlot LeftCoreSlot;
	LeftCoreSlot.RelativeTransform = FTransform(FRotator::ZeroRotator, FVector(-20.0, -24.0, 15.0));
	MechanicalCoreActorSlots.Add(LeftCoreSlot);
	FMechanicalCoreActorSlot RightCoreSlot;
	RightCoreSlot.RelativeTransform = FTransform(FRotator::ZeroRotator, FVector(-20.0, 24.0, 15.0));
	MechanicalCoreActorSlots.Add(RightCoreSlot);
}

UAbilitySystemComponent* ARobotCharacter::GetAbilitySystemComponent() const
{
	return AbilitySystemComponent;
}

FVector ARobotCharacter::GetShootStartLocation() const
{
	// 如果存在摄像机，以摄像机位置为起点
	if (FollowCamera)
	{
		return FollowCamera->GetComponentLocation();
	}
	// 否则从角色眼睛位置
	return GetActorLocation() + FVector(0, 0, GetBaseAimRotation().Pitch);
}

FVector ARobotCharacter::GetShootDirection() const
{
	if (Controller)
	{
		return Controller->GetControlRotation().Vector();
	}
	return GetActorForwardVector();
}

// bool ARobotCharacter::GetCooldownRemainingForTag(FGameplayTag CooldownTag, float& OutTimeRemaining, float& OutDuration)
// {
// 	// 获取所有激活的 GameplayEffect
// 	const FActiveGameplayEffectsContainer& EffectContainer = AbilitySystemComponent->GetActiveGameplayEffects();
//
// 	for (auto It = EffectContainer.CreateConstIterator(); It; ++It)
// 	{
// 		const FActiveGameplayEffect& ActiveEffect = *It;
//
// 		// 检查这个 GE 是否授予了目标冷却标签（注意：使用 Spec.GetGrantedTags()）
// 		// 注意：在 UE 5.3+，UGameplayEffect::GetGrantedTags() 已弃用，
// 		FGameplayTagContainer OutContainer;
// 		ActiveEffect.Spec.GetAllGrantedTags(OutContainer);
// 		if (OutContainer.HasTag(CooldownTag))
// 		{
// 			// 获取剩余时间和持续时间
// 			OutTimeRemaining = ActiveEffect.GetTimeRemaining(AbilitySystemComponent->GetWorld()->GetTimeSeconds());
// 			OutDuration = ActiveEffect.GetDuration();
// 			return true;
// 		}
// 	}
// 	return false; // 未找到冷却，表示冷却已好
// }

ARobotPlayerState* ARobotCharacter::GetRobotPlayerState() const
{
	return CastChecked<ARobotPlayerState>(GetPlayerState(), ECastCheckedType::NullAllowed);
}

void ARobotCharacter::GetOwnedGameplayTags(FGameplayTagContainer& TagContainer) const
{
	TagContainer.Reset();
	if (AbilitySystemComponent)
	{
		AbilitySystemComponent->GetOwnedGameplayTags(TagContainer);
	}
}

bool ARobotCharacter::HasMatchingGameplayTag(FGameplayTag TagToCheck) const
{
	return AbilitySystemComponent && AbilitySystemComponent->HasMatchingGameplayTag(TagToCheck);
}

bool ARobotCharacter::HasAllMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const
{
	return AbilitySystemComponent
		? AbilitySystemComponent->HasAllMatchingGameplayTags(TagContainer)
		: TagContainer.IsEmpty();
}

bool ARobotCharacter::HasAnyMatchingGameplayTags(const FGameplayTagContainer& TagContainer) const
{
	return AbilitySystemComponent && AbilitySystemComponent->HasAnyMatchingGameplayTags(TagContainer);
}

void ARobotCharacter::PreInitializeComponents()
{
	Super::PreInitializeComponents();
}

void ARobotCharacter::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	// 角色蓝图已经提供健康组件；这里只缓存唯一实例，避免再创建同类组件导致重复事件。
	CachedHealthComponent = FindComponentByClass<URobotHealthComponent>();
	InitializeAbilitySystemFromPlayerState();
}

void ARobotCharacter::BeginPlay()
{
	Super::BeginPlay();
}

void ARobotCharacter::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority())
	{
		Server_ClearMechanicalCoreActors();
	}
	OnAbilitySystemUninitialized();
	Super::EndPlay(EndPlayReason);
}

void ARobotCharacter::Server_ClearMechanicalCoreActors()
{
	if (!HasAuthority())
	{
		return;
	}
	for (AActor* CoreActor : SpawnedMechanicalCoreActors)
	{
		if (IsValid(CoreActor))
		{
			CoreActor->Destroy();
		}
	}
	SpawnedMechanicalCoreActors.Reset();
}

void ARobotCharacter::Server_SetMechanicalCoreStates(const TArray<FReplicatedMechanicalCoreState>& States)
{
	if (!HasAuthority()) return;
	ReplicatedMechanicalCoreStates = States;
	OnRep_MechanicalCoreStates();
	ApplyMechanicalCoreActorTransforms();
	ForceNetUpdate();
}

void ARobotCharacter::OnRep_MechanicalCoreStates()
{
	ResetMechanicalCoreSelection();
	OnMechanicalCoreStatesChanged.Broadcast();
}

void ARobotCharacter::OnRep_SelectedMechanicalCoreSlotIndex()
{
	ApplyMechanicalCoreActorTransforms();
	OnMechanicalCoreSelectionChanged.Broadcast(SelectedMechanicalCoreSlotIndex);
}

void ARobotCharacter::Server_SetSelectedMechanicalCoreSlot(const int32 SlotIndex)
{
	if (!HasAuthority() || SlotIndex < 0 || SlotIndex >= GetMechanicalCoreSlotCount())
	{
		return;
	}
	SelectedMechanicalCoreSlotIndex = SlotIndex;
	ApplyMechanicalCoreActorTransforms();
	ForceNetUpdate();
}

bool ARobotCharacter::GetSelectedMechanicalCoreLaunchTransform(FTransform& OutTransform) const
{
	if (SpawnedMechanicalCoreActors.IsValidIndex(SelectedMechanicalCoreSlotIndex))
	{
		if (const AActor* CoreActor = SpawnedMechanicalCoreActors[SelectedMechanicalCoreSlotIndex])
		{
			OutTransform = CoreActor->GetActorTransform();
			return true;
		}
	}
	OutTransform = GetActorTransform();
	return false;
}

void ARobotCharacter::ApplyMechanicalCoreActorTransforms()
{
	const bool bHasSelectedTransform = !SelectedMechanicalCoreTransform.Equals(FTransform::Identity);
	for (int32 SlotIndex = 0; SlotIndex < SpawnedMechanicalCoreActors.Num(); ++SlotIndex)
	{
		AActor* CoreActor = SpawnedMechanicalCoreActors[SlotIndex];
		if (!IsValid(CoreActor))
		{
			continue;
		}
		FTransform SlotTransform = FTransform::Identity;
		bool bHasSlotTransform = false;
		if (PreinstalledMechanicalCoreTransforms.IsValidIndex(SlotIndex))
		{
			SlotTransform = PreinstalledMechanicalCoreTransforms[SlotIndex];
			bHasSlotTransform = true;
		}
		else if (MechanicalCoreActorSlots.IsValidIndex(SlotIndex))
		{
			SlotTransform = MechanicalCoreActorSlots[SlotIndex].RelativeTransform;
			bHasSlotTransform = true;
		}
		if (bHasSelectedTransform && SlotIndex == SelectedMechanicalCoreSlotIndex)
		{
			SlotTransform = SelectedMechanicalCoreTransform;
			bHasSlotTransform = true;
		}
		if (bHasSlotTransform)
		{
			CoreActor->SetActorRelativeTransform(SlotTransform);
		}
	}
}

void ARobotCharacter::Server_RefreshMechanicalCoreActors(const TArray<FMechanicalCoreActorSpawnData>& CoreActorData)
{
	if (!HasAuthority() || !GetWorld())
	{
		return;
	}
	Server_ClearMechanicalCoreActors();
	SpawnedMechanicalCoreActors.SetNum(GetMechanicalCoreSlotCount());
	const int32 Count = FMath::Min(CoreActorData.Num(), GetMechanicalCoreSlotCount());
	for (int32 SlotIndex = 0; SlotIndex < Count; ++SlotIndex)
	{
		const FMechanicalCoreActorSpawnData& Data = CoreActorData[SlotIndex];
		if (!Data.ActorClass.IsValid())
		{
			continue;
		}
		UClass* LoadedClass = Data.ActorClass.TryLoadClass<AActor>();
		if (!LoadedClass || !LoadedClass->IsChildOf(AMechanicalCoreActor::StaticClass()))
		{
			UE_LOG(LogTemplateCharacter, Warning,
				TEXT("机械核心 Actor 必须继承 AMechanicalCoreActor，Slot=%d Path=%s"),
				SlotIndex, *Data.ActorClass.ToString());
			continue;
		}
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.Owner = this;
		SpawnParameters.Instigator = this;
		SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AActor* CoreActor = GetWorld()->SpawnActor<AActor>(LoadedClass, GetActorTransform(), SpawnParameters);
		if (!IsValid(CoreActor))
		{
			continue;
		}
		CoreActor->SetReplicates(true);
		CoreActor->SetReplicateMovement(true);
		const FMechanicalCoreActorSlot* LegacySlot = MechanicalCoreActorSlots.IsValidIndex(SlotIndex)
			? &MechanicalCoreActorSlots[SlotIndex] : nullptr;
		USceneComponent* AttachParent = !LegacySlot || LegacySlot->SocketName.IsNone()
			? GetRootComponent() : GetMesh();
		CoreActor->AttachToComponent(AttachParent, FAttachmentTransformRules::KeepRelativeTransform,
			LegacySlot ? LegacySlot->SocketName : NAME_None);
		if (AMechanicalCoreActor* MechanicalCoreActor = Cast<AMechanicalCoreActor>(CoreActor))
		{
			MechanicalCoreActor->InitializeMechanicalCoreActor(Data.CoreKey, SlotIndex,
				Data.CurrentHealth, Data.MaxHealth, Data.CollisionChannel);
		}
		SpawnedMechanicalCoreActors[SlotIndex] = CoreActor;
	}
	ApplyMechanicalCoreActorTransforms();
}

void ARobotCharacter::Server_UpdateMechanicalCoreActors(
	const TArray<FMechanicalCoreActorSpawnData>& CoreActorData)
{
	if (!HasAuthority())
	{
		return;
	}
	const int32 Count = FMath::Min(CoreActorData.Num(), SpawnedMechanicalCoreActors.Num());
	for (int32 SlotIndex = 0; SlotIndex < Count; ++SlotIndex)
	{
		if (AMechanicalCoreActor* CoreActor = Cast<AMechanicalCoreActor>(
			SpawnedMechanicalCoreActors[SlotIndex]))
		{
			const FMechanicalCoreActorSpawnData& Data = CoreActorData[SlotIndex];
			CoreActor->UpdateMechanicalCoreActor(Data.CurrentHealth, Data.MaxHealth,
				Data.CollisionChannel);
		}
	}
}

void ARobotCharacter::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	InitializeAbilitySystemFromPlayerState();
}

void ARobotCharacter::OnRep_PlayerState()
{
	Super::OnRep_PlayerState();
	InitializeAbilitySystemFromPlayerState();
}

void ARobotCharacter::Reset()
{
	Super::Reset();
}

void ARobotCharacter::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ARobotCharacter, ReplicatedMechanicalCoreStates);
	DOREPLIFETIME(ARobotCharacter, SelectedMechanicalCoreSlotIndex);
}

void ARobotCharacter::PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker)
{
	Super::PreReplication(ChangedPropertyTracker);
}

void ARobotCharacter::FellOutOfWorld(const UDamageType& dmgType)
{
	UE_LOG(LogRobot, Log, TEXT("角色掉出世界"));
	if (CachedHealthComponent)
	{
		CachedHealthComponent->DamageSelfDestruct(true);
	}
	Super::FellOutOfWorld(dmgType);
}

//////////////////////////////////////////////////////////////////////////
// Input

void ARobotCharacter::NotifyControllerChanged()
{
	Super::NotifyControllerChanged();

	// Add Input Mapping Context
	if (ARobotPlayerController* PlayerController = Cast<ARobotPlayerController>(Controller))
	{
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PlayerController->GetLocalPlayer()))
		{
			Subsystem->AddMappingContext(DefaultMappingContext, 0);
		}
	}
}

void ARobotCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent))
	{
		// Jumping
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Started, this, &ARobotCharacter::JumpStarted);
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Completed, this, &ARobotCharacter::JumpCompleted);
		// Moving
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ARobotCharacter::Move);
		// Looking
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &ARobotCharacter::Look);
		//Attack
		EnhancedInputComponent->BindAction(AttackAction, ETriggerEvent::Started, this, &ARobotCharacter::AttackStarted);
		// 核心选择使用固定键位，选择状态只保留在本次运行。
		PlayerInputComponent->BindKey(EKeys::Q, IE_Pressed, this, &ARobotCharacter::SelectPreviousMechanicalCore);
		PlayerInputComponent->BindKey(EKeys::E, IE_Pressed, this, &ARobotCharacter::SelectNextMechanicalCore);
	}
	else
	{
		UE_LOG(LogTemplateCharacter, Error, TEXT("'%s' Failed to find an Enhanced Input component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."), *GetNameSafe(this));
	}
}

void ARobotCharacter::OnAbilitySystemInitialized()
{
	if (AbilitySystemComponent)
	{
		if (!CachedHealthComponent) CachedHealthComponent = FindComponentByClass<URobotHealthComponent>();
		ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
		AbilitySystemComponent->InitAbilityActorInfo(RobotPlayerState ? static_cast<AActor*>(RobotPlayerState) : this, this);
		AbilitySystemComponent->OnGameplayEffectAppliedDelegateToSelf.RemoveAll(this);
		AbilitySystemComponent->OnGameplayEffectAppliedDelegateToSelf.AddUObject(this, &ARobotCharacter::OnGameplayEffectApplied);
		if (CachedHealthComponent)
		{
			CachedHealthComponent->InitializeWithAbilitySystem(AbilitySystemComponent);
		}
	}
}

void ARobotCharacter::OnAbilitySystemUninitialized()
{
	if (AbilitySystemComponent)
	{
		AbilitySystemComponent->OnGameplayEffectAppliedDelegateToSelf.RemoveAll(this);
		if (CachedHealthComponent)
		{
			CachedHealthComponent->UninitializeFromAbilitySystem();
		}
	}
	AbilitySystemComponent = nullptr;
}

void ARobotCharacter::InitializeAbilitySystemFromPlayerState()
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	URobotAbilitySystemComponent* NewAbilitySystem = RobotPlayerState ? RobotPlayerState->GetRobotAbilitySystemComponent() : nullptr;
	if (AbilitySystemComponent == NewAbilitySystem && AbilitySystemComponent)
	{
		AbilitySystemComponent->InitAbilityActorInfo(RobotPlayerState, this);
		return;
	}
	OnAbilitySystemUninitialized();
	AbilitySystemComponent = NewAbilitySystem;
	OnAbilitySystemInitialized();
}

void ARobotCharacter::DisableMovementAndCollision()
{
	StopJumping();
	if (Controller)
	{
		if (!bHasPreDeathInputState)
		{
			bHasPreDeathInputState = true;
			bPreDeathMoveInputIgnored = Controller->IsMoveInputIgnored();
			bPreDeathLookInputIgnored = Controller->IsLookInputIgnored();
			const ARobotPlayerController* RobotController = Cast<ARobotPlayerController>(Controller);
			bPreDeathInputWasStreamingLocked = RobotController
				&& RobotController->IsHeroLockedForStreaming();
		}
		Controller->SetIgnoreMoveInput(true);
		Controller->SetIgnoreLookInput(true);
	}

	UCapsuleComponent* CapsuleComp = GetCapsuleComponent();
	check(CapsuleComp);
	if (!bHasPreDeathCapsuleCollision)
	{
		bHasPreDeathCapsuleCollision = true;
		PreDeathCapsuleCollisionProfile = CapsuleComp->GetCollisionProfileName();
		PreDeathCapsuleResponses = CapsuleComp->GetCollisionResponseToChannels();
		PreDeathCapsuleCollisionEnabled = CapsuleComp->GetCollisionEnabled();
	}
	CapsuleComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CapsuleComp->SetCollisionResponseToAllChannels(ECR_Ignore);

	const auto MoveComp = GetCharacterMovement();
	check(MoveComp);
	MoveComp->StopMovementImmediately();
	MoveComp->DisableMovement();
}

bool ARobotCharacter::CanJumpInternal_Implementation() const
{
	return AbilitySystemComponent && AbilitySystemComponent->CanPerformGameplayActions()
		&& Super::CanJumpInternal_Implementation();
}

void ARobotCharacter::EnableMovementAndCollision()
{
	if (Controller)
	{
		const ARobotPlayerController* RobotController = Cast<ARobotPlayerController>(Controller);
		const bool bStreamingLockedNow = RobotController && RobotController->IsHeroLockedForStreaming();
		const bool bRestoreSavedInput = bHasPreDeathInputState && !bPreDeathInputWasStreamingLocked;
		Controller->SetIgnoreMoveInput(bStreamingLockedNow
			|| (bRestoreSavedInput && bPreDeathMoveInputIgnored));
		Controller->SetIgnoreLookInput(bStreamingLockedNow
			|| (bRestoreSavedInput && bPreDeathLookInputIgnored));
		bHasPreDeathInputState = false;
		bPreDeathInputWasStreamingLocked = false;
	}

	UCapsuleComponent* CapsuleComp = GetCapsuleComponent();
	check(CapsuleComp);
	if (bHasPreDeathCapsuleCollision)
	{
		if (!PreDeathCapsuleCollisionProfile.IsNone())
		{
			CapsuleComp->SetCollisionProfileName(PreDeathCapsuleCollisionProfile);
		}
		CapsuleComp->SetCollisionResponseToChannels(PreDeathCapsuleResponses);
		CapsuleComp->SetCollisionEnabled(PreDeathCapsuleCollisionEnabled);
		bHasPreDeathCapsuleCollision = false;
	}
	else
	{
		CapsuleComp->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	}

	UCharacterMovementComponent* MoveComp = GetCharacterMovement();
	check(MoveComp);
	const ARobotPlayerController* RobotController = Cast<ARobotPlayerController>(Controller);
	if (!RobotController || !RobotController->IsHeroLockedForStreaming())
	{
		MoveComp->SetMovementMode(MOVE_Walking);
	}
}

void ARobotCharacter::OnGameplayEffectApplied(UAbilitySystemComponent* Source, const FGameplayEffectSpec& SpecApplied, FActiveGameplayEffectHandle ActiveHandle)
{
	// 1. 判断这个 GE 是否为伤害 GE（推荐使用 GameplayTag 进行过滤）
	// 假设你在伤害 GE 上打了一个标签 "Effect.Damage"
	// const FGameplayTagContainer& AssetTags = SpecApplied.Def->GetAssetTags();
	// if (AssetTags.HasTag(RobotDamageTags::SkillEffect_Hit_HitReact))
	// {
	// 	// 2. 获取伤害数值（从 ExecCalc 计算出的最终值，或者从 GE 的 Modifier 中读取）
	// 	float DamageMagnitude = 0.0f;
	// 	// 尝试从 SetByCaller 中读取（如果你在 ExecCalc 中设置了 Magnitude）
	// 	// if (!SpecApplied.GetSetByCallerMagnitude(FGameplayTag::RequestGameplayTag(FName("Data.Damage")), false, DamageMagnitude))
	// 	// {
	// 	// 	// 或者直接从计算出的 Modifier 中获取
	// 	// 	DamageMagnitude = SpecApplied.GetLevel(); // 示例，具体逻辑根据你的设计
	// 	// }
	//
	// 	// 客户端/单机：触发受击 GA（表现）
	// 	// 3. 构造事件数据并触发受击 GA
	// 	FGameplayEventData EventData;
	// 	EventData.Instigator = Source->GetAvatarActor();
	// 	EventData.Target = this;
	// 	EventData.EventMagnitude = DamageMagnitude;
	// 	EventData.ContextHandle = SpecApplied.GetEffectContext();
	// 	AbilitySystemComponent->HandleGameplayEvent(RobotDamageTags::SkillEffect_Hit_HitReact, &EventData);
	// }
}

void ARobotCharacter::JumpStarted()
{
	if (AbilitySystemComponent && AbilitySystemComponent->CanPerformGameplayActions())
	{
		Jump();
	}
}

void ARobotCharacter::JumpCompleted()
{
	StopJumping();
}

void ARobotCharacter::Move(const FInputActionValue& Value)
{
	if (!AbilitySystemComponent || !AbilitySystemComponent->CanPerformGameplayActions()) return;
	// input is a Vector2D
	FVector2D MovementVector = Value.Get<FVector2D>();

	if (Controller != nullptr)
	{
		// find out which way is forward
		const FRotator Rotation = Controller->GetControlRotation();
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// get forward vector
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);

		// get right vector 
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

		// add movement 
		AddMovementInput(ForwardDirection, MovementVector.Y);
		AddMovementInput(RightDirection, MovementVector.X);
	}
}

void ARobotCharacter::Look(const FInputActionValue& Value)
{
	if (!AbilitySystemComponent || !AbilitySystemComponent->CanPerformGameplayActions()) return;
	// input is a Vector2D
	FVector2D LookAxisVector = Value.Get<FVector2D>();

	if (Controller != nullptr)
	{
		// add yaw and pitch input to controller
		AddControllerYawInput(LookAxisVector.X);
		AddControllerPitchInput(LookAxisVector.Y);
	}
}

void ARobotCharacter::AttackStarted()
{
	if (AbilitySystemComponent && AbilitySystemComponent->CanPerformGameplayActions())
	{
		AbilitySystemComponent->Server_UseSelectedMechanicalCoreSkill();
	}
}

void ARobotCharacter::ResetMechanicalCoreSelection()
{
	SelectedMechanicalCoreSlotIndex = INDEX_NONE;
	for (const FReplicatedMechanicalCoreState& State : ReplicatedMechanicalCoreStates)
	{
		if (State.SkillTag.IsValid())
		{
			SelectedMechanicalCoreSlotIndex = State.SlotIndex;
			if (AbilitySystemComponent)
			{
				AbilitySystemComponent->Server_SelectMechanicalCore(State.CoreKey);
			}
			OnMechanicalCoreSelectionChanged.Broadcast(SelectedMechanicalCoreSlotIndex);
			return;
		}
	}
	OnMechanicalCoreSelectionChanged.Broadcast(INDEX_NONE);
}

void ARobotCharacter::SelectPreviousMechanicalCore()
{
	if (!AbilitySystemComponent || ReplicatedMechanicalCoreStates.IsEmpty()) return;
	int32 CandidateIndex = INDEX_NONE;
	for (int32 Index = ReplicatedMechanicalCoreStates.Num() - 1; Index >= 0; --Index)
	{
		if (ReplicatedMechanicalCoreStates[Index].SkillTag.IsValid()
			&& ReplicatedMechanicalCoreStates[Index].SlotIndex < SelectedMechanicalCoreSlotIndex)
		{
			CandidateIndex = Index;
			break;
		}
	}
	if (CandidateIndex == INDEX_NONE)
	{
		for (int32 Index = ReplicatedMechanicalCoreStates.Num() - 1; Index >= 0; --Index)
		{
			if (ReplicatedMechanicalCoreStates[Index].SkillTag.IsValid())
			{
				CandidateIndex = Index;
				break;
			}
		}
	}
	if (CandidateIndex == INDEX_NONE) return;
	const FReplicatedMechanicalCoreState& State = ReplicatedMechanicalCoreStates[CandidateIndex];
	SelectedMechanicalCoreSlotIndex = State.SlotIndex;
	AbilitySystemComponent->Server_SelectMechanicalCore(State.CoreKey);
	OnMechanicalCoreSelectionChanged.Broadcast(SelectedMechanicalCoreSlotIndex);
}

void ARobotCharacter::SelectNextMechanicalCore()
{
	if (!AbilitySystemComponent || ReplicatedMechanicalCoreStates.IsEmpty()) return;
	for (const FReplicatedMechanicalCoreState& State : ReplicatedMechanicalCoreStates)
	{
		if (State.SkillTag.IsValid() && State.SlotIndex > SelectedMechanicalCoreSlotIndex)
		{
			SelectedMechanicalCoreSlotIndex = State.SlotIndex;
			AbilitySystemComponent->Server_SelectMechanicalCore(State.CoreKey);
			OnMechanicalCoreSelectionChanged.Broadcast(SelectedMechanicalCoreSlotIndex);
			return;
		}
	}
	ResetMechanicalCoreSelection();
}

