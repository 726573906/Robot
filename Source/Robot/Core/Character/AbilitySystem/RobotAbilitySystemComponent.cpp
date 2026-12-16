// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotAbilitySystemComponent.h"

#include "Net/UnrealNetwork.h"
#include "AbilitySystemInterface.h"
#include "Robot/RobotGameplayTags.h"
#include "Robot/RobotLogChannels.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Character/Components/RobotHealthComponent.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemSettings.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeTags.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeSystemTags.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"
#include "Robot/Core/Character/RobotCharacter.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/TalentTree/TalentTreeComponent.h"
#include "Robot/Modules/Player/PlayerDataSubsystem.h"
#include "Robot/Modules/Buildings/Revive/ReviveBuilding.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Components/CapsuleComponent.h"
#include "Robot/Modules/WeatherTime/TimeSubsystem.h"
#include "TimerManager.h"

namespace
{
	/** 死亡与濒死状态共享的伤害免疫来源，恢复正常状态时只移除这一来源。 */
	const FName DeathStateDamageImmunitySource(TEXT("DeathState"));
	/** 属性、温度和 Buff 固定每五秒由服务器结算一次。 */
	constexpr float AttributeTickSeconds = 5.0f;
}

FRobotReviveConfig::FRobotReviveConfig()
{
	ReviveAttributes.Add(RobotAttributeTags::XAttrKey_Base_EnergyCapacity, 100.0f);
	ReviveAttributes.Add(RobotAttributeTags::XAttrKey_Base_Core, 100.0f);
	ReviveAttributes.Add(RobotAttributeTags::XAttrKey_Base_Structure, 100.0f);
}


URobotAbilitySystemComponent::URobotAbilitySystemComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	InputPressedSpecHandles.Reset();
	InputReleasedSpecHandles.Reset();
	InputHeldSpecHandles.Reset();

	RobotAttributeContainer = CreateDefaultSubobject<UPlayerBaseAttributeContainer>(TEXT("RobotAttributeContainer"));
	TalentAttributeContainer = CreateDefaultSubobject<UTalentAttributeContainer>(TEXT("TalentAttributeContainer"));
	MechanicalCoreListAttributeContainer = CreateDefaultSubobject<UMechanicalCoreListAttributeContainer>(
		TEXT("MechanicalCoreListAttributeContainer"));
	RobotAttributeContainer->AddChild(TalentAttributeContainer);
	RobotAttributeContainer->AddChild(MechanicalCoreListAttributeContainer);
	const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
	CurrentTemperature = Settings ? Settings->DefaultStandardTemperature : 20.0f;
	StandardTemperature = CurrentTemperature;
}

void URobotAbilitySystemComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(AttributeTickTimer);
		GetWorld()->GetTimerManager().ClearTimer(NearDeathTimer);
		GetWorld()->GetTimerManager().ClearTimer(ManualReviveRetryTimer);
		GetWorld()->GetTimerManager().ClearTimer(DeferredDamageRetryTimer);
	}
	Super::EndPlay(EndPlayReason);
}

void URobotAbilitySystemComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(URobotAbilitySystemComponent, CurrentTemperature);
	DOREPLIFETIME(URobotAbilitySystemComponent, StandardTemperature);
	DOREPLIFETIME(URobotAbilitySystemComponent, ActiveBuffs);
	DOREPLIFETIME(URobotAbilitySystemComponent, LastDamageEvent);
	DOREPLIFETIME(URobotAbilitySystemComponent, DeathState);
	DOREPLIFETIME(URobotAbilitySystemComponent, DeathReason);
	DOREPLIFETIME(URobotAbilitySystemComponent, NearDeathEndServerTime);
	DOREPLIFETIME(URobotAbilitySystemComponent, bTeammateRevivePending);
	DOREPLIFETIME(URobotAbilitySystemComponent, ReplicatedCurrentAttributes);
	DOREPLIFETIME(URobotAbilitySystemComponent, ReplicatedTotalAttributes);
}

void URobotAbilitySystemComponent::InitAbilityActorInfo(AActor* InOwnerActor, AActor* InAvatarActor)
{
	Super::InitAbilityActorInfo(InOwnerActor, InAvatarActor);
	if (GetOwnerRole() == ROLE_Authority
		&& (DeathState == ERobotDeathState::Death || DeathState == ERobotDeathState::DBNO))
	{
		Server_AddDamageImmunitySource(DeathStateDamageImmunitySource);
	}
	RefreshAvatarDeathPresentation();
	if (InOwnerActor->HasAuthority())
	{
		StartAttributeTick();
		if (!bVitalAttributesInitialized && !XAttribute.IsEmpty())
		{
			Server_InitializeAttributes(XAttribute);
		}
		if (SkillAbility)
		{
			GiveSkillAbility(SkillAbility);
		}
		if (HitEffectAbility)
		{
			GiveSkillAbility(HitEffectAbility);
		}
		if (DieAbility)
		{
			GiveSkillAbility(DieAbility);
		}
	}
}

void URobotAbilitySystemComponent::OnRep_DeathState(ERobotDeathState OldDeathState)
{
	if (OldDeathState == DeathState) return;
	if (DeathState == ERobotDeathState::Alive)
	{
		ClearGameplayTags();
	}
	RefreshAvatarDeathPresentation();
}

void URobotAbilitySystemComponent::RefreshAvatarDeathPresentation()
{
	if (ARobotCharacter* Character = Cast<ARobotCharacter>(GetAvatarActor()))
	{
		if (URobotHealthComponent* HealthComponent = Character->GetRobotHealthComponent()) HealthComponent->HandleDeathStateChanged(DeathState);
		if (DeathState == ERobotDeathState::Death || DeathState == ERobotDeathState::DBNO)
			Character->DisableMovementAndCollision();
		else if (DeathState == ERobotDeathState::Alive) Character->EnableMovementAndCollision();
	}
}

void URobotAbilitySystemComponent::OnRep_Temperature()
{
	OnTemperatureChanged.Broadcast(CurrentTemperature, StandardTemperature);
}

void URobotAbilitySystemComponent::OnRep_ActiveBuffs()
{
	RefreshMovementFromBuffs();
	OnBuffsChanged.Broadcast();
}

void URobotAbilitySystemComponent::OnRep_LastDamageEvent()
{
	BroadcastDamageEvent(LastDamageEvent);
}

void URobotAbilitySystemComponent::Multicast_DamageSynchronized_Implementation(const FRobotDamageEvent& DamageEvent)
{
	BroadcastDamageEvent(DamageEvent);
}

void URobotAbilitySystemComponent::BroadcastDamageEvent(const FRobotDamageEvent& DamageEvent)
{
	if (DamageEvent.Sequence <= 0 || BroadcastDamageSequences.Contains(DamageEvent.Sequence)) return;
	BroadcastDamageSequences.Add(DamageEvent.Sequence);
	if (BroadcastDamageSequences.Num() > 64)
	{
		int32 OldestSequence = MAX_int32;
		for (const int32 Sequence : BroadcastDamageSequences) OldestSequence = FMath::Min(OldestSequence, Sequence);
		BroadcastDamageSequences.Remove(OldestSequence);
	}
	OnDamageSynchronized.Broadcast(DamageEvent);
}

bool URobotAbilitySystemComponent::Server_RequestManualRevive()
{
	if (GetOwnerRole() != ROLE_Authority)
	{
		return false;
	}
	const bool bResumingPaidDeathTransaction = DeathState == ERobotDeathState::Death && bManualReviveCostAlreadyPaid;
	const bool bStartingNearDeathRespawn = IsTeammateReviveState(DeathState, DeathReason);
	if ((!bStartingNearDeathRespawn && !bResumingPaidDeathTransaction)
		|| bManualRevivePending
		|| bTeammateRevivePending)
	{
		return false;
	}
	if (ReviveConfig.ReviveAttributes.IsEmpty())
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : ReviveConfig.ReviveAttributes)
	{
		if (!Pair.Key.IsValid() || UAttributeContainer::IsDerivedAttribute(Pair.Key)
			|| !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}
	const float* ReviveEnergy = ReviveConfig.ReviveAttributes.Find(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
	const float* ReviveCore = ReviveConfig.ReviveAttributes.Find(RobotAttributeTags::XAttrKey_Base_Core);
	const float* ReviveStructure = ReviveConfig.ReviveAttributes.Find(RobotAttributeTags::XAttrKey_Base_Structure);
	if (!ReviveEnergy || !ReviveCore || !ReviveStructure
		|| *ReviveEnergy <= 0.0f || *ReviveCore <= 0.0f || *ReviveStructure <= 0.0f)
	{
		return false;
	}
	ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner());
	ARobotCharacter* Character = PlayerState ? PlayerState->GetRobotCharacter() : nullptr;
	if (!PlayerState || !PlayerState->GetUniqueId().IsValid() || !Character || !ReviveConfig.bUseSpawnPoint)
	{
		return false;
	}
	FTransform ManualReviveTransform = FTransform::Identity;
	const bool bHasReviveBuilding = AReviveBuilding::FindServerReviveTransform(GetWorld(), Character->GetActorLocation(), ManualReviveTransform);
	if (!bHasReviveBuilding)
	{
		AGameModeBase* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr;
		AActor* SpawnPoint = GameMode ? GameMode->FindPlayerStart(PlayerState->GetRobotPlayerController(), TEXT("")) : nullptr;
		if (!IsValid(SpawnPoint))
		{
			UE_LOG(LogRobot, Warning, TEXT("手动复活失败：没有复活工作台或可用出生点。UserId=%s"),
				*PlayerState->GetUniqueId().ToString());
			return false;
		}
		ManualReviveTransform = SpawnPoint->GetActorTransform();
	}
	// 复活点由建筑相对偏移或 PlayerStart 直接决定，按业务约定不执行自动安全落点修正。
	ManualReviveTransform.SetScale3D(FVector::OneVector);

	UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	UInventorySubsystem* InventorySubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	const bool bResumingPaidTransaction = bManualReviveCostAlreadyPaid;
	const bool bNeedsItem = ReviveConfig.bRequireItemCost && !bResumingPaidTransaction;
	const bool bNeedsCurrency = ReviveConfig.bRequireCurrencyCost && !bResumingPaidTransaction;
	if (!bResumingPaidTransaction) ManualReviveTransactionId.Reset();
	if ((bNeedsItem && (ReviveConfig.RequiredItemId.IsEmpty() || ReviveConfig.RequiredItemCount <= 0))
		|| (bNeedsCurrency && (ReviveConfig.CurrencyItemId.IsEmpty() || ReviveConfig.CurrencyCost <= 0)))
	{
		UE_LOG(LogRobot, Warning, TEXT("手动复活失败：复活道具或金钱费用尚未配置。Owner=%s"), *GetNameSafe(GetOwner()));
		return false;
	}
	if ((bNeedsItem || bNeedsCurrency) && (!Inventory || !InventorySubsystem))
	{
		return false;
	}
	TArray<FItemData> OriginalItems;
	TArray<FItemData> PaidItems;
	if (Inventory)
	{
		Inventory->Server_GetItems(OriginalItems);
		if (bNeedsItem && !Inventory->Server_ConsumeItemNoSave(ReviveConfig.RequiredItemId, ReviveConfig.RequiredItemCount))
		{
			return false;
		}
		if (bNeedsCurrency && !Inventory->Server_ConsumeItemNoSave(ReviveConfig.CurrencyItemId, ReviveConfig.CurrencyCost))
		{
			Inventory->Server_InitItem(OriginalItems);
			return false;
		}
		Inventory->Server_GetItems(PaidItems);
	}
	if (bNeedsItem || bNeedsCurrency)
	{
		ManualReviveTransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	}
	const FString ReviveTransactionId = ManualReviveTransactionId;

	const TMap<FGameplayTag, float> ReviveAttributes = ReviveConfig.ReviveAttributes;
	const TWeakObjectPtr<URobotAbilitySystemComponent> WeakThis(this);
	const TWeakObjectPtr<ARobotCharacter> WeakCharacter(Character);
	const FTransform SpawnTransform = ManualReviveTransform;
	const auto CompleteRevive = [WeakThis, WeakCharacter, SpawnTransform, ReviveAttributes]()
	{
		URobotAbilitySystemComponent* ASC = WeakThis.Get();
		ARobotCharacter* CurrentCharacter = WeakCharacter.Get();
		if (!ASC || !CurrentCharacter || ASC->DeathState != ERobotDeathState::Death)
		{
			return false;
		}
		const FTransform DeathTransform = CurrentCharacter->GetActorTransform();
		if (!CurrentCharacter->SetActorTransform(
			SpawnTransform, false, nullptr, ETeleportType::TeleportPhysics)) return false;
		ASC->bManualRevivePending = false;
		ASC->bManualReviveCostAlreadyPaid = false;
		if (ASC->GetWorld()) ASC->GetWorld()->GetTimerManager().ClearTimer(ASC->ManualReviveRetryTimer);
		if (ASC->XAttribute.IsEmpty() || !ASC->Server_InitializeAttributes(ASC->XAttribute))
		{
			ASC->bManualRevivePending = true;
			ASC->bManualReviveCostAlreadyPaid = true;
			CurrentCharacter->SetActorTransform(DeathTransform, false, nullptr, ETeleportType::TeleportPhysics);
			return false;
		}
		if (!ASC->Server_RelifeWithAttributesInternal(
			ReviveAttributes, ERobotDeathState::Death, false))
		{
			ASC->bManualRevivePending = true;
			ASC->bManualReviveCostAlreadyPaid = true;
			CurrentCharacter->SetActorTransform(DeathTransform, false, nullptr, ETeleportType::TeleportPhysics);
			return false;
		}
		ASC->ManualReviveTransactionId.Reset();
		if (const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(ASC->GetOwner()); PlayerState && ASC->GetWorld() && ASC->GetWorld()->GetGameInstance())
		{
			if (UPlayerDataSubsystem* PlayerData = ASC->GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>())
			{
				PlayerData->Server_SaveRuntimeData(PlayerState->GetUniqueId());
			}
		}
		return true;
	};
	const TWeakObjectPtr<UInventoryComponent> WeakInventory(Inventory);
	const TWeakObjectPtr<UInventorySubsystem> WeakInventorySubsystem(InventorySubsystem);
	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const auto FinishAttempt = [WeakThis, WeakInventory, WeakInventorySubsystem, UserId, OriginalItems, PaidItems, CompleteRevive, bResumingPaidTransaction, ReviveTransactionId](const bool bDeathDropCommitted, const bool bCanRestoreSource, const bool bCostSaveSucceeded)
	{
		URobotAbilitySystemComponent* ASC = WeakThis.Get();
		if (bDeathDropCommitted)
		{
			const auto FinishCommittedRevive = [WeakThis, CompleteRevive](const bool bPaymentFinalized)
			{
				URobotAbilitySystemComponent* CurrentASC = WeakThis.Get();
				const bool bRevived = bPaymentFinalized && CompleteRevive();
				if (!bRevived && CurrentASC)
				{
					CurrentASC->bManualRevivePending = true;
					CurrentASC->bManualReviveCostAlreadyPaid = true;
					CurrentASC->SchedulePaidManualReviveRetry();
				}
			};
			if (WeakInventorySubsystem.IsValid() && !ReviveTransactionId.IsEmpty())
			{
				WeakInventorySubsystem->CompleteManualReviveTransaction(UserId, ReviveTransactionId,
					FinishCommittedRevive);
			}
			else
			{
				FinishCommittedRevive(true);
			}
			return;
		}
		// 死亡掉落尚未提交时可完整恢复费用；提交后背包已进入世界箱，不能再次写回造成复制。
		if (bCanRestoreSource && !bResumingPaidTransaction)
		{
			const auto FinishRefund = [WeakThis, WeakInventory, WeakInventorySubsystem, PaidItems, UserId](const bool bRefundSaved)
			{
				if (URobotAbilitySystemComponent* CurrentASC = WeakThis.Get())
				{
					if (bRefundSaved)
					{
						CurrentASC->bManualRevivePending = false;
						CurrentASC->bManualReviveCostAlreadyPaid = false;
						CurrentASC->ManualReviveTransactionId.Reset();
						if (CurrentASC->GetWorld())
						{
							CurrentASC->GetWorld()->GetTimerManager().ClearTimer(
								CurrentASC->ManualReviveRetryTimer);
						}
					}
					else
					{
						// 退款失败时以当前存档缓存恢复运行时背包；PaidItems 是旧快照，可能覆盖期间已成功的事务。
						if (WeakInventory.IsValid())
						{
							const TArray<FItemData> CurrentItems = WeakInventorySubsystem.IsValid()
								? WeakInventorySubsystem->GetItemDatas(UserId) : PaidItems;
							WeakInventory->Server_InitItem(CurrentItems);
						}
						CurrentASC->bManualRevivePending = true;
						CurrentASC->bManualReviveCostAlreadyPaid = true;
						CurrentASC->SchedulePaidManualReviveRetry();
					}
					if (CurrentASC->GetWorld() && CurrentASC->GetWorld()->GetGameInstance())
					{
						if (UPlayerDataSubsystem* PlayerData = CurrentASC->GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>())
						{
							PlayerData->Server_SaveRuntimeData(UserId);
						}
					}
				}
			};
			if (WeakInventory.IsValid()) WeakInventory->Server_InitItem(OriginalItems);
			if (bCostSaveSucceeded && WeakInventorySubsystem.IsValid() && !ReviveTransactionId.IsEmpty())
			{
				WeakInventorySubsystem->RollbackManualReviveTransaction(UserId, ReviveTransactionId,
					OriginalItems, FinishRefund);
			}
			else
			{
				FinishRefund(true);
			}
		}
		else if (ASC)
		{
			// 已付费请求或已提交死亡箱不能结束为失败；保留运行时标志并自动续接，避免重新收费。
			ASC->bManualRevivePending = true;
			ASC->bManualReviveCostAlreadyPaid = true;
			ASC->SchedulePaidManualReviveRetry();
		}
	};
	bManualRevivePending = true;
	const TWeakObjectPtr<ARobotPlayerState> WeakPlayerState(PlayerState);
	const auto ContinuePaidRevive = [WeakThis, WeakPlayerState, FinishAttempt](const bool bCostSaveSucceeded)
	{
		ARobotPlayerState* State = WeakPlayerState.Get();
		URobotAbilitySystemComponent* ASC = WeakThis.Get();
		if (!State || !ASC)
		{
			FinishAttempt(false, true, bCostSaveSucceeded);
			return;
		}
		if (ASC->DeathState == ERobotDeathState::DBNO)
		{
			ASC->FinalizeDeath([FinishAttempt, bCostSaveSucceeded](const bool bDropSucceeded, const bool bCanRestoreSource)
			{
				FinishAttempt(bDropSucceeded, bCanRestoreSource, bCostSaveSucceeded);
			});
			return;
		}
		State->HandleServerManualReviveDrop(
			[FinishAttempt, bCostSaveSucceeded](const bool bDropSucceeded, const bool bCanRestoreSource)
		{
			FinishAttempt(bDropSucceeded, bCanRestoreSource, bCostSaveSucceeded);
		});
	};
	const auto PersistPaidRevive = [WeakThis, UserId, ContinuePaidRevive, FinishAttempt](const bool bCostSaveSucceeded)
	{
		URobotAbilitySystemComponent* ASC = WeakThis.Get();
		UPlayerDataSubsystem* PlayerData = ASC && ASC->GetWorld() && ASC->GetWorld()->GetGameInstance() ? ASC->GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>() : nullptr;
		if (!ASC || !PlayerData)
		{
			FinishAttempt(false, true, bCostSaveSucceeded);
			return;
		}
		ASC->bManualReviveCostAlreadyPaid = true;
		PlayerData->Server_SaveRuntimeData(UserId,
			[ContinuePaidRevive, FinishAttempt, bCostSaveSucceeded](const bool bRuntimeSaved)
		{
			if (bRuntimeSaved)
			{
				ContinuePaidRevive(bCostSaveSucceeded);
			}
			else
			{
				FinishAttempt(false, true, bCostSaveSucceeded);
			}
		});
	};
	if ((bNeedsItem || bNeedsCurrency) && Inventory && InventorySubsystem)
	{
		InventorySubsystem->BeginManualReviveTransaction(UserId, ReviveTransactionId,
			OriginalItems, PaidItems,
			[PersistPaidRevive, FinishAttempt](const bool bSaved)
		{
			if (!bSaved)
			{
				FinishAttempt(false, true, bSaved);
				return;
			}
			PersistPaidRevive(true);
		});
		return true;
	}
	PersistPaidRevive(false);
	return true;
}

bool URobotAbilitySystemComponent::Server_RestorePendingManualRevive(const FString& PersistedTransactionId)
{
	if (GetOwnerRole() != ROLE_Authority
		|| (DeathState != ERobotDeathState::Death && DeathState != ERobotDeathState::DBNO))
	{
		return false;
	}
	FGuid ParsedTransactionId;
	if (!PersistedTransactionId.IsEmpty()
		&& !FGuid::Parse(PersistedTransactionId, ParsedTransactionId))
	{
		return false;
	}
	ManualReviveTransactionId = PersistedTransactionId;
	bManualReviveCostAlreadyPaid = true;
	bManualRevivePending = false;
	if (Server_RequestManualRevive())
	{
		return true;
	}
	bManualRevivePending = true;
	SchedulePaidManualReviveRetry();
	return true;
}

void URobotAbilitySystemComponent::SchedulePaidManualReviveRetry()
{
	if (GetOwnerRole() != ROLE_Authority || !GetWorld()
		|| GetWorld()->GetTimerManager().IsTimerActive(ManualReviveRetryTimer))
	{
		return;
	}
	const TWeakObjectPtr<URobotAbilitySystemComponent> WeakThis(this);
	GetWorld()->GetTimerManager().SetTimer(ManualReviveRetryTimer,
		[WeakThis]()
		{
			if (URobotAbilitySystemComponent* ASC = WeakThis.Get())
			{
				ASC->bManualRevivePending = false;
				ASC->bManualReviveCostAlreadyPaid = true;
				if (!ASC->Server_RequestManualRevive()) ASC->SchedulePaidManualReviveRetry();
			}
		}, 1.0f, false);
}

bool URobotAbilitySystemComponent::Server_RequestDeathLocationRevive()
{
	return false; // 玩家主动复活固定回出生点；原地复活只允许队友入口。
}

bool URobotAbilitySystemComponent::Server_RequestTeammateRevive(APlayerState* Reviver)
{
	if (GetOwnerRole() != ROLE_Authority || !IsTeammateReviveState(DeathState, DeathReason)
		|| bTeammateRevivePending
		|| bManualRevivePending
		|| !IsValid(Reviver) || Reviver == GetOwner())
	{
		return false;
	}
	const APawn* ReviverPawn = Reviver->GetPawn();
	AActor* TargetAvatar = GetAvatarActor();
	if (!ReviverPawn || !TargetAvatar
		|| !FMath::IsFinite(ReviveConfig.TeammateReviveDistance)
		|| ReviveConfig.TeammateReviveDistance <= 0.0f
		|| FVector::DistSquared(ReviverPawn->GetActorLocation(), TargetAvatar->GetActorLocation())
			> FMath::Square(ReviveConfig.TeammateReviveDistance))
	{
		return false;
	}
	ARobotPlayerState* RobotReviver = Cast<ARobotPlayerState>(Reviver);
	URobotAbilitySystemComponent* ReviverASC = RobotReviver ? RobotReviver->GetRobotAbilitySystemComponent() : nullptr;
	if (!ReviverASC || (ReviverASC->DeathState != ERobotDeathState::Alive
		&& ReviverASC->DeathState != ERobotDeathState::Immortal)
		|| ReviverASC->bEnergyRecoveryPending)
	{
		return false;
	}
	float PerItem = FindEnergyRecoveryPerItem(ReviveConfig.TeammateEnergyItemId);
	if (PerItem <= 0.0f && FMath::IsFinite(ReviveConfig.TeammateEnergyPerItem))
	{
		PerItem = ReviveConfig.TeammateEnergyPerItem;
	}
	UInventoryComponent* ReviverInventory = RobotReviver->GetComponentByClass<UInventoryComponent>();
	UInventorySubsystem* InventorySubsystem = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (ReviveConfig.TeammateEnergyItemId.IsEmpty() || ReviveConfig.TeammateEnergyItemCount <= 0
		|| !FMath::IsFinite(PerItem) || PerItem <= 0.0f
		|| !ReviverInventory || !InventorySubsystem || !RobotReviver->GetUniqueId().IsValid())
	{
		return false;
	}
	const double RecoveryEnergyDouble = static_cast<double>(PerItem) * static_cast<double>(ReviveConfig.TeammateEnergyItemCount);
	if (!FMath::IsFinite(RecoveryEnergyDouble) || RecoveryEnergyDouble <= 0.0) return false;
	const float RecoveryEnergy = static_cast<float>(FMath::Min<double>(RecoveryEnergyDouble, MAX_flt));
	if (ReviverInventory->Server_GetItemCount(ReviveConfig.TeammateEnergyItemId)
		< ReviveConfig.TeammateEnergyItemCount)
	{
		return false;
	}
	TArray<FItemData> OriginalItems;
	ReviverInventory->Server_GetItems(OriginalItems);
	TMap<FGameplayTag, float> OriginalTargetAttributes;
	if (RobotAttributeContainer)
	{
		OriginalTargetAttributes = RobotAttributeContainer->GetCurrentAttribute();
	}
	const float OriginalNearDeathSeconds = GetNearDeathRemainingSeconds();
	const FUniqueNetIdRepl ReviverUserId = RobotReviver->GetUniqueId();
	const ARobotPlayerState* TargetPlayerState = Cast<ARobotPlayerState>(GetOwner());
	const FUniqueNetIdRepl TargetUserId = TargetPlayerState
		? TargetPlayerState->GetUniqueId() : FUniqueNetIdRepl();
	if (!TargetUserId.IsValid()) return false;
	const FString ReviveItemTransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	FItemData ReviveItemChange;
	ReviveItemChange.Slot = INDEX_NONE;
	ReviveItemChange.ItemId = ReviveConfig.TeammateEnergyItemId;
	ReviveItemChange.Count = -ReviveConfig.TeammateEnergyItemCount;
	TArray<FItemData> ReviveItemChanges;
	ReviveItemChanges.Add(ReviveItemChange);
	bTeammateRevivePending = true;
	ReviverASC->bEnergyRecoveryPending = true;
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	const TWeakObjectPtr<URobotAbilitySystemComponent> WeakThis(this);
	const TWeakObjectPtr<URobotAbilitySystemComponent> WeakReviverASC(ReviverASC);
	const TWeakObjectPtr<UInventorySubsystem> WeakInventorySubsystem(InventorySubsystem);
	InventorySubsystem->BeginRecoveryItemTransaction(ReviverUserId, ReviveItemTransactionId,
		TargetUserId, OriginalItems,
		[WeakThis, WeakReviverASC, WeakInventorySubsystem, ReviverUserId,
			ReviveItemTransactionId, ReviveItemChanges, OriginalItems, OriginalTargetAttributes,
			OriginalNearDeathSeconds, RecoveryEnergy](const bool bPrepared)
	{
		URobotAbilitySystemComponent* PreparingASC = WeakThis.Get();
		UInventorySubsystem* PreparedInventory = WeakInventorySubsystem.Get();
		if (!bPrepared || !PreparingASC || !PreparedInventory)
		{
			if (PreparingASC) PreparingASC->bTeammateRevivePending = false;
			if (URobotAbilitySystemComponent* ReviverAbility = WeakReviverASC.Get())
			{
				ReviverAbility->bEnergyRecoveryPending = false;
			}
			return;
		}
		PreparedInventory->ApplyInventoryBatchTransaction(ReviverUserId, ReviveItemTransactionId,
			ReviveItemChanges,
		[WeakThis, WeakReviverASC, WeakInventorySubsystem, ReviverUserId, ReviveItemTransactionId,
			OriginalItems, OriginalTargetAttributes, OriginalNearDeathSeconds, RecoveryEnergy](const bool bSaved)
	{
		URobotAbilitySystemComponent* ASC = WeakThis.Get();
		const auto ClearPendingFlags = [WeakThis, WeakReviverASC]()
		{
			if (URobotAbilitySystemComponent* CurrentASC = WeakThis.Get())
			{
				CurrentASC->bTeammateRevivePending = false;
				if (AActor* AbilityOwner = CurrentASC->GetOwner()) AbilityOwner->ForceNetUpdate();
			}
			if (URobotAbilitySystemComponent* CurrentReviverASC = WeakReviverASC.Get())
			{
				CurrentReviverASC->bEnergyRecoveryPending = false;
			}
		};
		bool bRevived = false;
		if (ASC && bSaved && IsTeammateReviveState(ASC->DeathState, ASC->DeathReason))
		{
			TMap<FGameplayTag, float> Values;
			const float MaxEnergy = FMath::Max(1.0f, ASC->GetPlayerBaseAttributeLimit(RobotAttributeTags::XAttrKey_Base_EnergyCapacity));
			Values.Add(RobotAttributeTags::XAttrKey_Base_EnergyCapacity,
				FMath::Clamp(RecoveryEnergy, 1.0f, MaxEnergy));
			Values.Add(RobotAttributeTags::XAttrKey_Base_Core, FMath::Max(1.0f,
				ASC->GetPlayerBaseAttributeValue(RobotAttributeTags::XAttrKey_Base_Core)));
			Values.Add(RobotAttributeTags::XAttrKey_Base_Structure, FMath::Max(1.0f,
				ASC->GetPlayerBaseAttributeValue(RobotAttributeTags::XAttrKey_Base_Structure)));
			bRevived = ASC->Server_RelifeWithAttributesInternal(
				Values, ERobotDeathState::DBNO, false);
		}
		if (!bRevived)
		{
			ClearPendingFlags();
			if (WeakInventorySubsystem.IsValid())
			{
				WeakInventorySubsystem->RollbackRecoveryItemTransaction(ReviverUserId,
					ReviveItemTransactionId, OriginalItems, FRobotWriteSaveCallback());
			}
			return;
		}
		const ARobotPlayerState* TargetState = ASC ? Cast<ARobotPlayerState>(ASC->GetOwner()) : nullptr;
		UPlayerDataSubsystem* PlayerData = ASC && ASC->GetWorld() && ASC->GetWorld()->GetGameInstance() ? ASC->GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>() : nullptr;
		if (!TargetState || !TargetState->GetUniqueId().IsValid() || !PlayerData)
		{
			if (ASC)
			{
				ASC->DeathState = ERobotDeathState::DBNO;
				ASC->DeathReason = RobotAttributeSystemTags::DeathReason_EnergyDepleted;
				ASC->Server_InitializeAttributes(OriginalTargetAttributes);
				ASC->Server_AddDamageImmunitySource(DeathStateDamageImmunitySource);
				ASC->Server_RestoreNearDeathCountdown(FMath::Max(0.1f, OriginalNearDeathSeconds));
				ASC->RefreshAvatarDeathPresentation();
			}
			ClearPendingFlags();
			if (WeakInventorySubsystem.IsValid())
			{
				WeakInventorySubsystem->RollbackRecoveryItemTransaction(ReviverUserId,
					ReviveItemTransactionId, OriginalItems, FRobotWriteSaveCallback());
			}
			return;
		}
		const FUniqueNetIdRepl CommittedTargetUserId = TargetState->GetUniqueId();
		// 弱引用 PlayerData：即使目标 ASC 在运行态保存回调前失效，仍能清理目标侧回执。
		const TWeakObjectPtr<UPlayerDataSubsystem> WeakPlayerData(PlayerData);
		PlayerData->Server_SaveRuntimeDataWithRecoveryReceipt(CommittedTargetUserId, ReviveItemTransactionId,
			[WeakThis, WeakReviverASC, WeakInventorySubsystem, WeakPlayerData, ReviverUserId,
				ReviveItemTransactionId, OriginalItems, OriginalTargetAttributes, OriginalNearDeathSeconds,
				CommittedTargetUserId]
			(const bool bRuntimeSaved)
		{
			URobotAbilitySystemComponent* CurrentASC = WeakThis.Get();
			const bool bRuntimeFailed = !bRuntimeSaved;
			UPlayerDataSubsystem* CurrentPlayerData = WeakPlayerData.Get();
			if (!CurrentPlayerData && CurrentASC && CurrentASC->GetWorld() && CurrentASC->GetWorld()->GetGameInstance())
			{
				CurrentPlayerData = CurrentASC->GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>();
			}
			// 运行态保存失败时，无论目标当前 DeathState 是否仍为 Alive，都必须清理目标侧回执，
			// 避免下次登录把未落盘的复活收益误判为已消费，也避免回执永久残留。
			if (bRuntimeFailed && CurrentPlayerData)
			{
				CurrentPlayerData->RemoveRecoveryItemTransactionReceipt(CommittedTargetUserId,
					ReviveItemTransactionId);
			}

			// 只有在目标仍存活、运行态又未落盘时，才会真正撤销复活收益并退还付款方道具。
			// 目标已再次死亡（或 ASC 弱指针失效无从撤销）都视为“收益已消费”，付款方完成扣费。
			const bool bUndoRevive = bRuntimeFailed && CurrentASC
				&& CurrentASC->DeathState == ERobotDeathState::Alive;
			if (bUndoRevive)
			{
				CurrentASC->DeathState = ERobotDeathState::DBNO;
				CurrentASC->DeathReason = RobotAttributeSystemTags::DeathReason_EnergyDepleted;
				CurrentASC->Server_InitializeAttributes(OriginalTargetAttributes);
				CurrentASC->Server_AddDamageImmunitySource(DeathStateDamageImmunitySource);
				CurrentASC->Server_RestoreNearDeathCountdown(FMath::Max(0.1f, OriginalNearDeathSeconds));
				CurrentASC->RefreshAvatarDeathPresentation();
				if (CurrentPlayerData)
				{
					CurrentPlayerData->Server_SaveRuntimeData(CommittedTargetUserId);
				}
			}
			if (CurrentASC)
			{
				CurrentASC->bTeammateRevivePending = false;
				if (AActor* AbilityOwner = CurrentASC->GetOwner()) AbilityOwner->ForceNetUpdate();
			}
			if (URobotAbilitySystemComponent* CurrentReviverASC = WeakReviverASC.Get())
			{
				CurrentReviverASC->bEnergyRecoveryPending = false;
			}
			if (!WeakInventorySubsystem.IsValid())
			{
				// 背包服务已失效：付款事务仍留在存档日志中，由登录恢复链按目标侧回执收敛。
				return;
			}
			if (!bRuntimeFailed || !bUndoRevive)
			{
				// 运行态保存成功，或失败但复活收益已被消费：付款方完成扣费。
				WeakInventorySubsystem->CompleteRecoveryItemTransaction(ReviverUserId, ReviveItemTransactionId);
			}
			else
			{
				// 运行态保存失败且复活收益已回退：退还付款方道具。
				WeakInventorySubsystem->RollbackRecoveryItemTransaction(ReviverUserId,
					ReviveItemTransactionId, OriginalItems, FRobotWriteSaveCallback());
			}
		});
	});
	});
	return true;
}

bool URobotAbilitySystemComponent::Server_RelifeWithAttributes(const TMap<FGameplayTag, float>& ReviveAttributes)
{
	return Server_RelifeWithAttributesInternal(ReviveAttributes, ERobotDeathState::DBNO, true);
}

bool URobotAbilitySystemComponent::Server_RelifeWithAttributesInternal(const TMap<FGameplayTag, float>& ReviveAttributes, const ERobotDeathState ExpectedState, const bool bPersistRuntime)
{
	if (GetOwnerRole() != ROLE_Authority
		|| (ExpectedState != ERobotDeathState::Death && ExpectedState != ERobotDeathState::DBNO)
		|| DeathState != ExpectedState
		|| (ExpectedState == ERobotDeathState::DBNO
			&& !IsTeammateReviveState(DeathState, DeathReason)))
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : ReviveAttributes)
	{
		if (!Pair.Key.IsValid() || UAttributeContainer::IsDerivedAttribute(Pair.Key)
			|| !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}
	const float* Energy = ReviveAttributes.Find(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
	const float* Core = ReviveAttributes.Find(RobotAttributeTags::XAttrKey_Base_Core);
	const float* Structure = ReviveAttributes.Find(RobotAttributeTags::XAttrKey_Base_Structure);
	if (!Energy || !Core || !Structure || *Energy <= 0.0f || *Core <= 0.0f || *Structure <= 0.0f)
	{
		return false;
	}
	if (GetXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_EnergyCapacity) <= 0.0f
		|| GetXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_Core) <= 0.0f
		|| GetXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_Structure) <= 0.0f)
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : ReviveAttributes)
	{
		const float MaxValue = GetPlayerBaseAttributeLimit(Pair.Key);
		Server_SetPlayerBaseAttribute(Pair.Key, FMath::Clamp(Pair.Value, 0.0f, MaxValue));
	}
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(NearDeathTimer);
	NearDeathEndServerTime = 0.0f;
	DeathState = ERobotDeathState::Alive;
	DeathReason = FGameplayTag();
	Server_RemoveDamageImmunitySource(DeathStateDamageImmunitySource);
	if (ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner()))
	{
		PlayerState->HandleServerRelife(bPersistRuntime);
	}
	ClearGameplayTags();
	RefreshAvatarDeathPresentation();
	return true;
}

bool URobotAbilitySystemComponent::CanPerformGameplayActions() const
{
	return IsGameplayActionStateAllowed(DeathState)
		&& !bTeammateRevivePending;
}

bool URobotAbilitySystemComponent::IsGameplayActionStateAllowed(const ERobotDeathState State)
{
	return State == ERobotDeathState::Alive || State == ERobotDeathState::Immortal;
}

bool URobotAbilitySystemComponent::IsTeammateReviveState(const ERobotDeathState State, const FGameplayTag Reason)
{
	return State == ERobotDeathState::DBNO && Reason == RobotAttributeSystemTags::DeathReason_EnergyDepleted;
}

void URobotAbilitySystemComponent::ClearGameplayTags()
{
	SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dying, 0);
	SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dead, 0);
}

bool URobotAbilitySystemComponent::Server_AddDamageImmunitySource(const FName Source)
{
	if (GetOwnerRole() != ROLE_Authority || Source.IsNone())
	{
		return false;
	}
	if (DamageImmunitySources.Contains(Source))
	{
		return true;
	}
	DamageImmunitySources.Add(Source);
	AddLooseGameplayTag(TAG_Gameplay_DamageImmunity, 1,
		EGameplayTagReplicationState::TagAndCountToAll);
	return true;
}

bool URobotAbilitySystemComponent::Server_RemoveDamageImmunitySource(const FName Source)
{
	if (GetOwnerRole() != ROLE_Authority || Source.IsNone()
		|| DamageImmunitySources.Remove(Source) <= 0)
	{
		return false;
	}
	RemoveLooseGameplayTag(TAG_Gameplay_DamageImmunity, 1,
		EGameplayTagReplicationState::TagAndCountToAll);
	return true;
}

bool URobotAbilitySystemComponent::IsDamageImmune() const
{
	return HasMatchingGameplayTag(TAG_Gameplay_DamageImmunity);
}

void URobotAbilitySystemComponent::GiveSkillAbility(TSubclassOf<URobotGameplayAbility> PhaseAbility)
{
	if (GetOwnerRole() != ROLE_Authority || !PhaseAbility || FindAbilitySpecFromClass(PhaseAbility))
	{
		return;
	}
	FGameplayAbilitySpec PhaseSpec(PhaseAbility);
	URobotGameplayAbility* RobotAbility = PhaseAbility.GetDefaultObject();
	Server_AddSkill(RobotAbility->GetTag(), RobotAbility);
	GiveAbility(PhaseSpec);
}

void URobotAbilitySystemComponent::Req_UseSkill_Implementation(FGameplayTag SkillTag)
{
	if (!CanPerformGameplayActions() || !SkillTag.IsValid())
	{
		return;
	}

	for (const FGameplayAbilitySpec& Spec : GetActivatableAbilities())
	{
		if (const URobotGameplayAbility* RobotAbility = Cast<URobotGameplayAbility>(Spec.Ability))
		{
			if (RobotAbility->GetTag() == SkillTag)
			{
				const TSubclassOf<URobotGameplayAbility> AbilityClass = RobotAbility->GetClass();
				const bool bCoreAbility = MechanicalCoreAbilityByKey.FindKey(AbilityClass) != nullptr;
				if (bCoreAbility)
				{
					const TSubclassOf<URobotGameplayAbility>* SelectedClass = MechanicalCoreAbilityByKey.Find(SelectedMechanicalCoreKey);
					const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(SelectedMechanicalCoreKey);
					if (!SelectedClass || *SelectedClass != AbilityClass || !State || State->bIsDamaged)
					{
						return;
					}
				}
				TryActivateAbility(Spec.Handle, true);
				return;
			}
		}
	}
}

void URobotAbilitySystemComponent::Server_AddSkill(FGameplayTag SkillTag, URobotGameplayAbility* Ability)
{
	if (SkillTag.IsValid())
	{
		SkillMap.Add(SkillTag, Ability->SkillData);
		if (GetOwnerRole() == ROLE_Authority)
		{
			Client_AddSkill(SkillTag, Ability->SkillData);
		}
	}
}

void URobotAbilitySystemComponent::Client_AddSkill_Implementation(FGameplayTag SkillTag, FSkillGameplayAbilityData SkillData)
{
	if (SkillTag.IsValid())
	{
		SkillMap.Add(SkillTag, SkillData);
	}
}


void URobotAbilitySystemComponent::Server_RemoveSkill(FGameplayTag SkillTag)
{
	SkillMap.Remove(SkillTag);
	if (GetOwnerRole() == ROLE_Authority)
	{
		Client_RemoveSkill(SkillTag);
	}
}

bool URobotAbilitySystemComponent::Server_GrantMechanicalCoreAbility(const FString& CoreKey, TSubclassOf<URobotGameplayAbility> AbilityClass)
{
	if (GetOwnerRole() != ROLE_Authority || CoreKey.IsEmpty() || !AbilityClass)
	{
		return false;
	}
	Server_RemoveMechanicalCoreAbility(CoreKey);
	FMechanicalCoreAbilityGrant* ExistingGrant = MechanicalCoreAbilityGrants.Find(AbilityClass);
	if (ExistingGrant)
	{
		++ExistingGrant->ReferenceCount;
		MechanicalCoreAbilityByKey.Add(CoreKey, AbilityClass);
		return true;
	}

	URobotGameplayAbility* AbilityDefault = AbilityClass.GetDefaultObject();
	if (!AbilityDefault || !AbilityDefault->GetTag().IsValid())
	{
		return false;
	}
	FMechanicalCoreAbilityGrant Grant;
	Grant.ReferenceCount = 1;
	Grant.SkillTag = AbilityDefault->GetTag();
	if (FGameplayAbilitySpec* ExistingSpec = FindAbilitySpecFromClass(AbilityClass))
	{
		Grant.Handle = ExistingSpec->Handle;
		Grant.bOwnedHandle = false;
	}
	else
	{
		Grant.Handle = GiveAbility(FGameplayAbilitySpec(AbilityClass));
		Grant.bOwnedHandle = Grant.Handle.IsValid();
	}
	if (!Grant.Handle.IsValid())
	{
		return false;
	}
	MechanicalCoreAbilityGrants.Add(AbilityClass, Grant);
	MechanicalCoreAbilityByKey.Add(CoreKey, AbilityClass);
	Server_AddSkill(Grant.SkillTag, AbilityDefault);
	return true;
}

void URobotAbilitySystemComponent::Server_RemoveMechanicalCoreAbility(const FString& CoreKey)
{
	if (GetOwnerRole() != ROLE_Authority || CoreKey.IsEmpty())
	{
		return;
	}
	TSubclassOf<URobotGameplayAbility> AbilityClass;
	if (!MechanicalCoreAbilityByKey.RemoveAndCopyValue(CoreKey, AbilityClass))
	{
		return;
	}
	FMechanicalCoreAbilityGrant* Grant = MechanicalCoreAbilityGrants.Find(AbilityClass);
	if (!Grant || --Grant->ReferenceCount > 0)
	{
		return;
	}
	const FGameplayTag SkillTag = Grant->SkillTag;
	if (Grant->bOwnedHandle && Grant->Handle.IsValid())
	{
		ClearAbility(Grant->Handle);
	}
	MechanicalCoreAbilityGrants.Remove(AbilityClass);
	RebuildSkillEntry(SkillTag);
}

void URobotAbilitySystemComponent::Server_ClearMechanicalCoreAbilities()
{
	if (GetOwnerRole() != ROLE_Authority)
	{
		return;
	}
	TArray<FString> CoreKeys;
	MechanicalCoreAbilityByKey.GetKeys(CoreKeys);
	for (const FString& CoreKey : CoreKeys)
	{
		Server_RemoveMechanicalCoreAbility(CoreKey);
	}
	SelectedMechanicalCoreKey.Reset();
}

void URobotAbilitySystemComponent::ResetSelectedMechanicalCore()
{
	SelectedMechanicalCoreKey.Reset();
	int32 BestSlot = MAX_int32;
	for (const TPair<FString, TSubclassOf<URobotGameplayAbility>>& Pair : MechanicalCoreAbilityByKey)
	{
		const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(Pair.Key);
		if (!State || !State->SkillTag.IsValid() || State->SlotIndex >= BestSlot)
		{
			continue;
		}
		BestSlot = State->SlotIndex;
		SelectedMechanicalCoreKey = Pair.Key;
	}
}

void URobotAbilitySystemComponent::Server_SelectMechanicalCore_Implementation(const FString& CoreKey)
{
	if (GetOwnerRole() != ROLE_Authority || CoreKey.IsEmpty())
	{
		return;
	}
	const TSubclassOf<URobotGameplayAbility>* AbilityClass = MechanicalCoreAbilityByKey.Find(CoreKey);
	const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(CoreKey);
	if (!AbilityClass || !*AbilityClass || !State || !State->SkillTag.IsValid())
	{
		return;
	}
	SelectedMechanicalCoreKey = CoreKey;
	if (const FReplicatedMechanicalCoreState* SelectedState = MechanicalCoreCombatStates.Find(CoreKey))
	{
		if (ARobotCharacter* Character = Cast<ARobotCharacter>(GetAvatarActor()))
		{
			Character->Server_SetSelectedMechanicalCoreSlot(SelectedState->SlotIndex);
		}
	}
}

void URobotAbilitySystemComponent::Server_UseSelectedMechanicalCoreSkill_Implementation()
{
	if (GetOwnerRole() != ROLE_Authority || !CanPerformGameplayActions())
	{
		return;
	}
	const TSubclassOf<URobotGameplayAbility>* AbilityClass = MechanicalCoreAbilityByKey.Find(SelectedMechanicalCoreKey);
	const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(SelectedMechanicalCoreKey);
	if (!AbilityClass || !*AbilityClass || !State || !State->SkillTag.IsValid() || State->bIsDamaged)
	{
		return;
	}
	if (const FGameplayAbilitySpec* Spec = FindAbilitySpecFromClass(*AbilityClass))
	{
		TryActivateAbility(Spec->Handle, true);
	}
}

bool URobotAbilitySystemComponent::GetSelectedMechanicalCoreState(FReplicatedMechanicalCoreState& OutState) const
{
	const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(SelectedMechanicalCoreKey);
	if (!State)
	{
		return false;
	}
	OutState = *State;
	return true;
}

bool URobotAbilitySystemComponent::CanActivateMechanicalCoreAbility(
	const TSubclassOf<URobotGameplayAbility> AbilityClass) const
{
	if (!AbilityClass || MechanicalCoreAbilityByKey.FindKey(AbilityClass) == nullptr)
	{
		return true;
	}
	const TSubclassOf<URobotGameplayAbility>* SelectedClass = MechanicalCoreAbilityByKey.Find(SelectedMechanicalCoreKey);
	const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(SelectedMechanicalCoreKey);
	return SelectedClass && *SelectedClass == AbilityClass && State && State->SkillTag.IsValid() && !State->bIsDamaged;
}

void URobotAbilitySystemComponent::RebuildSkillEntry(const FGameplayTag& SkillTag)
{
	if (!SkillTag.IsValid())
	{
		return;
	}
	for (const FGameplayAbilitySpec& Spec : GetActivatableAbilities())
	{
		if (URobotGameplayAbility* Ability = Cast<URobotGameplayAbility>(Spec.Ability); Ability && Ability->GetTag() == SkillTag)
		{
			Server_AddSkill(SkillTag, Ability);
			return;
		}
	}
	Server_RemoveSkill(SkillTag);
}

void URobotAbilitySystemComponent::Client_RemoveSkill_Implementation(FGameplayTag SkillTag)
{
	SkillMap.Remove(SkillTag);
}

void URobotAbilitySystemComponent::Client_SetCooldownEndTime_Implementation(FGameplayTag CooldownTag, float EndTime)
{
	if (EndTime <= 0.0)
	{
		CooldownEndTimeMap.Remove(CooldownTag);
	}
	else
	{
		CooldownEndTimeMap.FindOrAdd(CooldownTag) = EndTime;
	}
}

void URobotAbilitySystemComponent::Server_SetCooldownEndTime_Implementation(FGameplayTag CooldownTag, double EndTime)
{
	if (!CooldownTag.IsValid())
		return;

	// 只有服务器才能设置冷却结束时间（保证权威）
	if (GetOwnerRole() != ROLE_Authority)
	{
		UE_LOG(LogTemp, Warning, TEXT("SetCooldownEndTime called on client, ignored."));
		return;
	}

	if (EndTime <= 0.0)
	{
		CooldownEndTimeMap.Remove(CooldownTag);
	}
	else
	{
		CooldownEndTimeMap.FindOrAdd(CooldownTag) = EndTime;
	}
	Client_SetCooldownEndTime(CooldownTag, EndTime);
}

float URobotAbilitySystemComponent::GetCooldownRemaining_Implementation(FGameplayTag CooldownTag) const
{
	if (!CooldownTag.IsValid())
	{
		return 0.0f;
	}

	if (const float* Found = CooldownEndTimeMap.Find(CooldownTag))
	{
		const float CurrentTime = GetWorld()->GetTimeSeconds();
		const float Remaining = *Found - CurrentTime;
		const float Left = Remaining > 0.0 ? Remaining : 0.0f;
		UE_LOG(LogTemp, Log, TEXT("CooldownRemaining: %f"), Left);
		return Left;
	}
	UE_LOG(LogTemp, Log, TEXT("CooldownRemaining: 0"));
	return 0.0f;
}

bool URobotAbilitySystemComponent::IsOnCooldown_Implementation(FGameplayTag CooldownTag) const
{
	return GetCooldownRemaining_Implementation(CooldownTag) > 0.0f;
}

float URobotAbilitySystemComponent::GetSkillCD_Implementation(FGameplayTag CooldownTag) const
{
	if (const auto Skill = SkillMap.Find(CooldownTag))
	{
		return Skill->SkillCD;
	}
	return 0.0f;
}

void URobotAbilitySystemComponent::AbilitySpecInputPressed(FGameplayAbilitySpec& Spec)
{
	Super::AbilitySpecInputPressed(Spec);
}

void URobotAbilitySystemComponent::AbilitySpecInputReleased(FGameplayAbilitySpec& Spec)
{
	Super::AbilitySpecInputReleased(Spec);
}

void URobotAbilitySystemComponent::NotifyAbilityActivated(const FGameplayAbilitySpecHandle Handle, UGameplayAbility* Ability)
{
	Super::NotifyAbilityActivated(Handle, Ability);
}

void URobotAbilitySystemComponent::NotifyAbilityFailed(const FGameplayAbilitySpecHandle Handle, UGameplayAbility* Ability, const FGameplayTagContainer& FailureReason)
{
	Super::NotifyAbilityFailed(Handle, Ability, FailureReason);
	if (IsOwnerActorAuthoritative())
	{
		const ARobotPlayerState* RobotPlayerState = Cast<ARobotPlayerState>(GetOwnerActor());
		const ARobotPlayerController* Controller = RobotPlayerState
			? RobotPlayerState->GetRobotPlayerController() : nullptr;
		if (Controller && !Controller->IsLocalController())
		{
			Client_NotifyAbilityFailed(Ability, FailureReason);
			return;
		}
	}
	HandleAbilityFailed(Ability, FailureReason);
}

void URobotAbilitySystemComponent::NotifyAbilityEnded(FGameplayAbilitySpecHandle Handle, UGameplayAbility* Ability, bool bWasCancelled)
{
	Super::NotifyAbilityEnded(Handle, Ability, bWasCancelled);
}

void URobotAbilitySystemComponent::ApplyAbilityBlockAndCancelTags(const FGameplayTagContainer& AbilityTags, UGameplayAbility* RequestingAbility, bool bEnableBlockTags, const FGameplayTagContainer& BlockTags, bool bExecuteCancelTags, const FGameplayTagContainer& CancelTags)
{
	Super::ApplyAbilityBlockAndCancelTags(AbilityTags, RequestingAbility, bEnableBlockTags, BlockTags, bExecuteCancelTags, CancelTags);
}

void URobotAbilitySystemComponent::HandleChangeAbilityCanBeCanceled(const FGameplayTagContainer& AbilityTags, UGameplayAbility* RequestingAbility, bool bCanBeCanceled)
{
	Super::HandleChangeAbilityCanBeCanceled(AbilityTags, RequestingAbility, bCanBeCanceled);
}

void URobotAbilitySystemComponent::HandleAbilityFailed(const UGameplayAbility* Ability, const FGameplayTagContainer& FailureReason)
{
	ARobotPlayerState* RobotPlayerState = Cast<ARobotPlayerState>(GetOwnerActor());
	ARobotPlayerController* Controller = RobotPlayerState
		? RobotPlayerState->GetRobotPlayerController() : nullptr;
	if (!Controller || !Controller->IsLocalController())
	{
		return;
	}

	FText Message = NSLOCTEXT("RobotPrompt", "AbilityActivationFailed", "能力无法使用，请确认当前状态和使用条件。 ");
	const auto HasFailureTag = [&FailureReason](const TCHAR* TagName)
	{
		const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(FName(TagName), false);
		return Tag.IsValid() && FailureReason.HasTag(Tag);
	};
	if (HasFailureTag(TEXT("Ability.ActivateFail.Cost")))
	{
		Message = NSLOCTEXT("RobotPrompt", "AbilityCostFailed", "能力无法使用：所需资源不足。 ");
	}
	else if (HasFailureTag(TEXT("Ability.ActivateFail.Cooldown")))
	{
		Message = NSLOCTEXT("RobotPrompt", "AbilityCooldownFailed", "能力仍在冷却中。 ");
	}
	else if (HasFailureTag(TEXT("Ability.ActivateFail.TagsBlocked")))
	{
		Message = NSLOCTEXT("RobotPrompt", "AbilityBlockedFailed", "当前状态禁止使用该能力。 ");
	}
	else if (HasFailureTag(TEXT("Ability.ActivateFail.TagsMissing")))
	{
		Message = NSLOCTEXT("RobotPrompt", "AbilityTagsMissingFailed", "能力无法使用：缺少必要条件。 ");
	}
	else if (HasFailureTag(TEXT("Ability.ActivateFail.Networking")))
	{
		Message = NSLOCTEXT("RobotPrompt", "AbilityNetworkFailed", "能力请求未通过服务器校验，请重试。 ");
	}

	Controller->NotifyClientPrompt(TEXT("Ability.ActivationFailed"), Message, ERobotPromptSeverity::Warning);
}

bool URobotAbilitySystemComponent::Server_InitializeAttributes(const TMap<FGameplayTag, float>& InAttributes)
{
	if (GetOwnerRole() != ROLE_Authority || !RobotAttributeContainer || InAttributes.IsEmpty())
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : InAttributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}

	if (!RobotAttributeContainer->InitCurrentAttribute(InAttributes))
	{
		return false;
	}
	BuildReplicatedAttributeSnapshot(RobotAttributeContainer, ReplicatedCurrentAttributes, true);
	BuildReplicatedAttributeSnapshot(RobotAttributeContainer, ReplicatedTotalAttributes, false);
	RefreshMovementFromBuffs();
	RefreshVitalAttributeInitialization();
	if (!bVitalAttributesInitialized)
	{
		UE_LOG(LogRobot, Warning,
			TEXT("属性初始化缺少 Core、Structure 或 EnergyCapacity，死亡检查暂不启用。Owner=%s"),
			*GetNameSafe(GetOwner()));
	}
	else
	{
		EvaluateDeathAfterAttributeChange(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
	}
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	// 各属性层可能按独立存档异步加载；基础层成功即算初始化成功，总属性可稍后补全。
	return true;
}

void URobotAbilitySystemComponent::Server_GetAttributeRuntimeState(float& OutTemperature, TArray<FActiveRobotBuff>& OutBuffs, FGameplayTag& OutDeathReason) const
{
	OutTemperature = CurrentTemperature;
	OutBuffs.Reset();
	for (const FActiveRobotBuff& Buff : ActiveBuffs)
	{
		const FRobotBuffConfig* Config = FindBuffConfig(Buff.BuffId);
		if (Config && Config->bPersistThroughSave) OutBuffs.Add(Buff);
	}
	OutDeathReason = DeathReason;
}

bool URobotAbilitySystemComponent::Server_ApplyAttributeRuntimeState(const float Temperature, const TArray<FActiveRobotBuff>& Buffs, const FGameplayTag SavedDeathReason)
{
	if (GetOwnerRole() != ROLE_Authority || !FMath::IsFinite(Temperature)
		|| (SavedDeathReason.IsValid() && !RobotAttributeSystemTags::IsDeathReason(SavedDeathReason)))
	{
		return false;
	}
	const FGameplayTag ResolvedReason = ResolveDeathReason();
	if ((DeathState == ERobotDeathState::Death && (!Buffs.IsEmpty()
			|| !SavedDeathReason.IsValid() || ResolvedReason != SavedDeathReason))
		|| (DeathState == ERobotDeathState::DBNO
			&& (SavedDeathReason != RobotAttributeSystemTags::DeathReason_EnergyDepleted
				|| ResolvedReason != RobotAttributeSystemTags::DeathReason_EnergyDepleted))
		|| (DeathState != ERobotDeathState::Death && DeathState != ERobotDeathState::DBNO
			&& SavedDeathReason.IsValid())
		|| (DeathState != ERobotDeathState::Death && DeathState != ERobotDeathState::DBNO
			&& DeathState != ERobotDeathState::Immortal && ResolvedReason.IsValid()))
	{
		return false;
	}
	TArray<FActiveRobotBuff> SafeBuffs;
	SafeBuffs.Reserve(Buffs.Num());
	for (const FActiveRobotBuff& SavedBuff : Buffs)
	{
		FActiveRobotBuff Buff = SavedBuff;
		const FRobotBuffConfig* Config = FindBuffConfig(Buff.BuffId);
		if (Buff.SourceId.IsNone() || !Buff.BuffId.IsValid() || !Buff.Type.IsValid() || Buff.Level <= 0
			|| !FMath::IsFinite(Buff.RemainingSeconds) || !FMath::IsFinite(Buff.LevelElapsedSeconds)
			|| !FMath::IsFinite(Buff.LevelChangeSecondsOverride) || Buff.LevelChangeSecondsOverride < 0.0f
			|| !Config || Config->Type != Buff.Type || !RobotAttributeSystemTags::IsBuffType(Config->Type)
			|| !RobotAttributeSystemTags::IsBuffMode(Config->Mode))
		{
			return false;
		}
		if (!Config->Levels.ContainsByPredicate([&Buff](const FRobotBuffLevelConfig& Level)
		{
			return Level.Level == Buff.Level;
		})) return false;
		if (!Buff.bDecaying && Config->Mode == RobotAttributeSystemTags::BuffMode_Fixed
			&& Buff.Level != Config->FixedLevel) return false;
		if (!Config->bPersistThroughSave) continue;
		Buff.Type = Config->Type;
		Buff.bPermanent = Config->DurationSeconds <= 0.0f;
		if (Buff.bPermanent) Buff.RemainingSeconds = 0.0f;
		SafeBuffs.Add(MoveTemp(Buff));
	}
	CurrentTemperature = Temperature;
	ActiveBuffs = MoveTemp(SafeBuffs);
	DeathReason = SavedDeathReason;
	if (DeathState == ERobotDeathState::Death || DeathState == ERobotDeathState::DBNO)
	{
		Server_AddDamageImmunitySource(DeathStateDamageImmunitySource);
	}
	else
	{
		Server_RemoveDamageImmunitySource(DeathStateDamageImmunitySource);
	}
	RefreshMovementFromBuffs();
	OnRep_Temperature();
	OnRep_ActiveBuffs();
	return true;
}

bool URobotAbilitySystemComponent::Server_AddMechanicalCoreAttributeContainer(UMechanicalCoreAttributeContainer* CoreContainer)
{
	if (GetOwnerRole() != ROLE_Authority || !MechanicalCoreListAttributeContainer
		|| !IsValid(CoreContainer) || CoreContainer->GetCoreItemId().IsEmpty()
		|| CoreContainer->GetKey().IsEmpty())
	{
		return false;
	}
	if (MechanicalCoreListAttributeContainer->GetChild(CoreContainer->GetKey()))
	{
		return false;
	}
	const TMap<FGameplayTag, float>& Attributes = CoreContainer->GetCurrentAttribute();
	if (Attributes.IsEmpty())
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : Attributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}
	if (!MechanicalCoreListAttributeContainer->AddChild(CoreContainer)) return false;
	return true;
}

void URobotAbilitySystemComponent::Server_ClearMechanicalCoreAttributes()
{
	if (GetOwnerRole() != ROLE_Authority || !RobotAttributeContainer
		|| !MechanicalCoreListAttributeContainer)
	{
		return;
	}
	TArray<FString> ChildKeys;
	MechanicalCoreListAttributeContainer->GetChildKeys(ChildKeys);
	for (const FString& Key : ChildKeys)
	{
		MechanicalCoreListAttributeContainer->RemoveChild(Key);
	}
}

bool URobotAbilitySystemComponent::Server_SetTalentAttributes(const TMap<FGameplayTag, float>& Attributes)
{
	if (GetOwnerRole() != ROLE_Authority || !RobotAttributeContainer)
	{
		return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : Attributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
	}
	if (!TalentAttributeContainer || !TalentAttributeContainer->InitCurrentAttribute(Attributes)) return false;
	Server_RefreshTotalAttributeState();
	return true;
}

void URobotAbilitySystemComponent::Server_SetMechanicalCoreCombatState(const FString& CoreKey, const FReplicatedMechanicalCoreState& State, const TMap<FGameplayTag, int32>& Resistances)
{
	if (GetOwnerRole() != ROLE_Authority || CoreKey.IsEmpty() || State.CoreKey != CoreKey
		|| State.CoreConfigId.IsEmpty()
		|| State.SlotIndex < 0
		|| !FMath::IsFinite(State.DamageShareWeight) || State.DamageShareWeight <= 0.0f
		|| !RobotAttributeSystemTags::IsCoreEquipmentType(State.EquipmentType)
		|| !FMath::IsFinite(State.AttackTemperatureDelta) || !FMath::IsFinite(State.SkillEnergyCost)
		|| State.SkillEnergyCost < 0.0f
		|| (State.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Attack
			&& State.DamageTypes.IsEmpty())
		|| (State.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Defense
			&& (!State.DamageTypes.IsEmpty() || !FMath::IsNearlyZero(State.AttackTemperatureDelta)
				|| !FMath::IsNearlyZero(State.SkillEnergyCost)))) return;
	for (const FGameplayTag& DamageType : State.DamageTypes)
	{
		if (!RobotDamageTags::IsRobotAttributeDamageType(DamageType)) return;
	}
	for (const TPair<FGameplayTag, float>& Pair : State.MaxAttributes)
	{
		const float* Current = State.CurrentAttributes.Find(Pair.Key);
		if (!Pair.Key.IsValid() || !Current || !FMath::IsFinite(Pair.Value)
			|| !FMath::IsFinite(*Current) || Pair.Value < 0.0f
			|| *Current < 0.0f || *Current > Pair.Value)
		{
			return;
		}
	}
	if (State.CurrentAttributes.Num() != State.MaxAttributes.Num()) return;
	for (const TPair<FGameplayTag, int32>& Resistance : Resistances)
	{
		if (!RobotAttributeSystemTags::IsBuffType(Resistance.Key) || Resistance.Value < 0) return;
	}
	MechanicalCoreCombatStates.Add(CoreKey, State);
	MechanicalCoreResistanceStates.Add(CoreKey, Resistances);
	RefreshMovementFromBuffs();
}

void URobotAbilitySystemComponent::Server_ClearMechanicalCoreCombatStates()
{
	if (GetOwnerRole() != ROLE_Authority) return;
	MechanicalCoreCombatStates.Reset();
	MechanicalCoreResistanceStates.Reset();
	MechanicalCoreProjectileConfigs.Reset();
	RefreshMovementFromBuffs();
}

void URobotAbilitySystemComponent::Server_SetMechanicalCoreProjectileConfig(
	const FString& CoreKey, const FMechanicalCoreProjectileConfig& Config)
{
	if (GetOwnerRole() != ROLE_Authority || CoreKey.IsEmpty())
	{
		return;
	}
	MechanicalCoreProjectileConfigs.Add(CoreKey, Config);
}

bool URobotAbilitySystemComponent::GetSelectedMechanicalCoreProjectileConfig(
	FMechanicalCoreProjectileConfig& OutConfig, FString& OutCoreKey) const
{
	OutConfig = FMechanicalCoreProjectileConfig();
	OutCoreKey = SelectedMechanicalCoreKey;
	if (OutCoreKey.IsEmpty())
	{
		return false;
	}
	const FMechanicalCoreProjectileConfig* Config = MechanicalCoreProjectileConfigs.Find(OutCoreKey);
	if (!Config || !Config->ProjectileClass)
	{
		return false;
	}
	OutConfig = *Config;
	return true;
}

void URobotAbilitySystemComponent::GetMechanicalCoreDamageTypes(const TSubclassOf<URobotGameplayAbility> AbilityClass, FGameplayTagContainer& OutTypes) const
{
	OutTypes.Reset();
	const TSubclassOf<URobotGameplayAbility>* SelectedClass = MechanicalCoreAbilityByKey.Find(SelectedMechanicalCoreKey);
	const bool bSelectedCoreMatches = SelectedClass && *SelectedClass == AbilityClass;
	TSet<FString> VisitedCoreKeys;
	for (const TPair<FString, TSubclassOf<URobotGameplayAbility>>& Pair : MechanicalCoreAbilityByKey)
	{
		if (!AbilityClass || Pair.Value != AbilityClass || (SelectedClass && !bSelectedCoreMatches) 
			|| (bSelectedCoreMatches && Pair.Key != SelectedMechanicalCoreKey)) continue;
		FString CoreKey = Pair.Key;
		int32 DotIndex = INDEX_NONE;
		if (CoreKey.FindChar(TEXT('.'), DotIndex)) CoreKey.LeftInline(DotIndex);
		if (VisitedCoreKeys.Contains(CoreKey)) continue;
		VisitedCoreKeys.Add(CoreKey);
		const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(CoreKey);
		if (State && (State->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Attack
			|| State->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet))
		{
			OutTypes.AppendTags(State->DamageTypes);
		}
	}
}

float URobotAbilitySystemComponent::GetMechanicalCoreAttackTemperatureDelta(const TSubclassOf<URobotGameplayAbility> AbilityClass) const
{
	float Result = 0.0f;
	const TSubclassOf<URobotGameplayAbility>* SelectedClass = MechanicalCoreAbilityByKey.Find(SelectedMechanicalCoreKey);
	const bool bSelectedCoreMatches = SelectedClass && *SelectedClass == AbilityClass;
	TSet<FString> VisitedCoreKeys;
	for (const TPair<FString, TSubclassOf<URobotGameplayAbility>>& Pair : MechanicalCoreAbilityByKey)
	{
		if (!AbilityClass || Pair.Value != AbilityClass || (SelectedClass && !bSelectedCoreMatches)
			|| (bSelectedCoreMatches && Pair.Key != SelectedMechanicalCoreKey)) continue;
		FString CoreKey = Pair.Key;
		int32 DotIndex = INDEX_NONE;
		if (CoreKey.FindChar(TEXT('.'), DotIndex)) CoreKey.LeftInline(DotIndex);
		if (VisitedCoreKeys.Contains(CoreKey)) continue;
		VisitedCoreKeys.Add(CoreKey);
		const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(CoreKey);
		if (State && (State->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Attack
			|| State->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet)
			&& FMath::IsFinite(State->AttackTemperatureDelta)) Result += State->AttackTemperatureDelta;
	}
	return Result;
}

float URobotAbilitySystemComponent::GetMechanicalCoreSkillEnergyCost(const TSubclassOf<URobotGameplayAbility> AbilityClass) const
{
	float Result = 0.0f;
	const TSubclassOf<URobotGameplayAbility>* SelectedClass = MechanicalCoreAbilityByKey.Find(SelectedMechanicalCoreKey);
	const bool bSelectedCoreMatches = SelectedClass && *SelectedClass == AbilityClass;
	TSet<FString> VisitedCoreKeys;
	for (const TPair<FString, TSubclassOf<URobotGameplayAbility>>& Pair : MechanicalCoreAbilityByKey)
	{
		if (!AbilityClass || Pair.Value != AbilityClass || (SelectedClass && !bSelectedCoreMatches)
			|| (bSelectedCoreMatches && Pair.Key != SelectedMechanicalCoreKey)) continue;
		FString CoreKey = Pair.Key;
		int32 DotIndex = INDEX_NONE;
		if (CoreKey.FindChar(TEXT('.'), DotIndex)) CoreKey.LeftInline(DotIndex);
		if (VisitedCoreKeys.Contains(CoreKey)) continue;
		VisitedCoreKeys.Add(CoreKey);
		const FReplicatedMechanicalCoreState* State = MechanicalCoreCombatStates.Find(CoreKey);
		if (State && (State->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Attack
			|| State->EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet)
			&& FMath::IsFinite(State->SkillEnergyCost)) Result += FMath::Max(0.0f, State->SkillEnergyCost);
	}
	return Result;
}

void URobotAbilitySystemComponent::BuildReplicatedAttributeSnapshot(UAttributeContainer* Container, TArray<FReplicatedRobotAttribute>& OutAttributes, const bool bUseCurrentValues)
{
	OutAttributes.Reset();
	if (!Container)
	{
		return;
	}
	TMap<FGameplayTag, float> Snapshot;
	if (bUseCurrentValues) Snapshot = Container->GetCurrentAttribute();
	else Snapshot = Container->GetAllXAttribute();
	TArray<FGameplayTag> Keys;
	Snapshot.GetKeys(Keys);
	Keys.Sort([](const FGameplayTag& Left, const FGameplayTag& Right)
	{
		return Left.ToString() < Right.ToString();
	});
	OutAttributes.Reserve(Keys.Num());
	for (const FGameplayTag& Key : Keys)
	{
		FReplicatedRobotAttribute& Item = OutAttributes.AddDefaulted_GetRef();
		Item.Attribute = Key;
		Item.Value = Snapshot.FindRef(Key);
	}
}

void URobotAbilitySystemComponent::Server_RefreshTotalAttributeState()
{
	if (!RobotAttributeContainer)
	{
		return;
	}
	RefreshMovementFromBuffs();
	RefreshVitalAttributeInitialization();
	if (AActor* AbilityOwner = GetOwner(); AbilityOwner && AbilityOwner->HasAuthority())
	{
		BuildReplicatedAttributeSnapshot(RobotAttributeContainer, ReplicatedTotalAttributes, false);
		EvaluateDeathAfterAttributeChange(RobotAttributeTags::XAttrKey_Base_Core);
		EvaluateDeathAfterAttributeChange(RobotAttributeTags::XAttrKey_Base_Structure);
		EvaluateDeathAfterAttributeChange(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
		AbilityOwner->ForceNetUpdate();
	}
}

void URobotAbilitySystemComponent::OnRep_CurrentAttributes()
{
	if (!RobotAttributeContainer) return;
	TMap<FGameplayTag, float> CurrentSnapshot;
	for (const FReplicatedRobotAttribute& Item : ReplicatedCurrentAttributes)
	{
		if (Item.Attribute.IsValid() && FMath::IsFinite(Item.Value))
		{
			CurrentSnapshot.Add(Item.Attribute, Item.Value);
		}
	}
	if (!RobotAttributeContainer->InitCurrentAttribute(CurrentSnapshot)) return;
	// 客户端没有服务器的子容器树，基础层更新后重新覆盖服务器复制的总属性缓存。
	TMap<FGameplayTag, float> TotalSnapshot;
	for (const FReplicatedRobotAttribute& Item : ReplicatedTotalAttributes)
	{
		if (Item.Attribute.IsValid() && FMath::IsFinite(Item.Value)) TotalSnapshot.Add(Item.Attribute, Item.Value);
	}
	if (!TotalSnapshot.IsEmpty()) RobotAttributeContainer->ApplyReplicatedXAttribute(TotalSnapshot);
	RefreshVitalAttributeInitialization();
}

void URobotAbilitySystemComponent::OnRep_TotalAttributes()
{
	if (!RobotAttributeContainer) return;
	TMap<FGameplayTag, float> Snapshot;
	for (const FReplicatedRobotAttribute& Item : ReplicatedTotalAttributes)
	{
		if (Item.Attribute.IsValid() && FMath::IsFinite(Item.Value))
		{
			Snapshot.Add(Item.Attribute, Item.Value);
		}
	}
	if (RobotAttributeContainer->ApplyReplicatedXAttribute(Snapshot))
	{
		RefreshVitalAttributeInitialization();
		RefreshMovementFromBuffs();
	}
}

void URobotAbilitySystemComponent::RefreshVitalAttributeInitialization()
{
	const FGameplayTag VitalTags[] =
	{
		RobotAttributeTags::XAttrKey_Base_Core,
		RobotAttributeTags::XAttrKey_Base_Structure,
		RobotAttributeTags::XAttrKey_Base_EnergyCapacity
	};
	bVitalAttributesInitialized = true;
	const TMap<FGameplayTag, float>* TotalAttributes = RobotAttributeContainer
		? &RobotAttributeContainer->GetAllXAttribute() : nullptr;
	for (const FGameplayTag& VitalTag : VitalTags)
	{
		if (!TotalAttributes || !TotalAttributes->Contains(VitalTag)
			|| !FMath::IsFinite(UAttributeContainer::GetAttrValue(*TotalAttributes, VitalTag)))
		{
			bVitalAttributesInitialized = false;
			break;
		}
	}
}

void URobotAbilitySystemComponent::EvaluateDeathAfterAttributeChange(const FGameplayTag& Attribute)
{
	if (bSuppressAutomaticDeathEvaluation || !bVitalAttributesInitialized
		|| DeathState == ERobotDeathState::Death || DeathState == ERobotDeathState::DBNO
		|| DeathState == ERobotDeathState::Immortal
		|| (Attribute != RobotAttributeTags::XAttrKey_Base_EnergyCapacity
			&& Attribute != RobotAttributeTags::XAttrKey_Base_Core
			&& Attribute != RobotAttributeTags::XAttrKey_Base_Structure))
	{
		return;
	}
	const FGameplayTag ResolvedReason = ResolveDeathReason();
	if (ResolvedReason.IsValid())
	{
		DeathReason = ResolvedReason;
		StartDie_Implementation();
	}
}

float URobotAbilitySystemComponent::GetXAttr_Implementation(const FGameplayTag& AttrKey)
{
	return RobotAttributeContainer ? RobotAttributeContainer->GetXAttr(AttrKey) : 0.0f;
}

float URobotAbilitySystemComponent::GetFinalDamage()
{
	return RobotAttributeContainer ? RobotAttributeContainer->GetFinalDamage() : 0.0f;
}

float URobotAbilitySystemComponent::GetCurrentXAttr_Implementation(const FGameplayTag& AttrKey)
{
	return RobotAttributeContainer
		? UAttributeContainer::GetAttrValue(RobotAttributeContainer->GetAllXAttribute(), AttrKey) : 0.0f;
}

float URobotAbilitySystemComponent::GetPlayerBaseAttributeValue(const FGameplayTag& Attribute) const
{
	return RobotAttributeContainer ? RobotAttributeContainer->GetCurrentXAttr(Attribute) : 0.0f;
}

float URobotAbilitySystemComponent::GetPlayerBaseAttributeLimit(const FGameplayTag& Attribute) const
{
	const float* ConfiguredValue = XAttribute.Find(Attribute);
	return ConfiguredValue && FMath::IsFinite(*ConfiguredValue)
		? FMath::Max(0.0f, *ConfiguredValue) : GetPlayerBaseAttributeValue(Attribute);
}

void URobotAbilitySystemComponent::Server_AddCurrentXAttr_Implementation(const FGameplayTag& AttrKey, float Value)
{
	if (GetOwnerRole() != ROLE_Authority || !AttrKey.IsValid()
		|| UAttributeContainer::IsDerivedAttribute(AttrKey) || !FMath::IsFinite(Value))
	{
		return;
	}
	const float CurrentValue = GetPlayerBaseAttributeValue(AttrKey);
	if (!FMath::IsFinite(CurrentValue) || (Value > 0.0f && CurrentValue > MAX_flt - Value)
		|| (Value < 0.0f && CurrentValue < -MAX_flt - Value))
	{
		return;
	}
	Server_SetPlayerBaseAttribute(AttrKey, CurrentValue + Value);
}

void URobotAbilitySystemComponent::Server_SetPlayerBaseAttribute(const FGameplayTag& AttrKey, const float Value)
{
	if (GetOwnerRole() != ROLE_Authority || !AttrKey.IsValid()
		|| UAttributeContainer::IsDerivedAttribute(AttrKey) || !FMath::IsFinite(Value))
	{
		return;
	}
	if (!RobotAttributeContainer)
	{
		return;
	}
	const bool bHadCurrentValue = RobotAttributeContainer->HasCurrentAttribute(AttrKey);
	const float OldValue = RobotAttributeContainer->GetCurrentXAttr(AttrKey);
	if (!RobotAttributeContainer->SetCurrentAttribute(AttrKey, FMath::Max(0.0f, Value)))
	{
		return;
	}
	const float NewValue = RobotAttributeContainer->GetCurrentXAttr(AttrKey);
	if (bHadCurrentValue && FMath::IsNearlyEqual(OldValue, NewValue))
	{
		return;
	}
	RefreshVitalAttributeInitialization();
	BuildReplicatedAttributeSnapshot(RobotAttributeContainer, ReplicatedCurrentAttributes, true);
	BuildReplicatedAttributeSnapshot(RobotAttributeContainer, ReplicatedTotalAttributes, false);
	EvaluateDeathAfterAttributeChange(AttrKey);
	if (const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner()); PlayerState && PlayerState->GetUniqueId().IsValid() && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UPlayerDataSubsystem* PlayerData = GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>())
		{
			PlayerData->Server_QueueRuntimeDataSave(PlayerState->GetUniqueId());
		}
	}
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
}

void URobotAbilitySystemComponent::StartAttributeTick()
{
	if (GetOwnerRole() != ROLE_Authority || !GetWorld()) return;
	RefreshSeasonStandardTemperature();
	RefreshStandardTemperature();
	if (!GetWorld()->GetTimerManager().IsTimerActive(AttributeTickTimer))
	{
		GetWorld()->GetTimerManager().SetTimer(AttributeTickTimer, this,
			&URobotAbilitySystemComponent::Server_AttributeTick, AttributeTickSeconds, true);
	}
}

void URobotAbilitySystemComponent::RefreshSeasonStandardTemperature()
{
	const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
	float NewSeasonal = Settings ? Settings->DefaultStandardTemperature : 20.0f;
	if (Settings && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (const UTimeSubsystem* Time = GetWorld()->GetGameInstance()->GetSubsystem<UTimeSubsystem>())
		{
			if (const float* Configured = Settings->SeasonStandardTemperatures.Find(Time->GetCalendarSnapshot().SeasonId); Configured && FMath::IsFinite(*Configured))
			{
				NewSeasonal = *Configured;
			}
		}
	}
	SeasonalStandardTemperature = NewSeasonal;
}

void URobotAbilitySystemComponent::RefreshStandardTemperature(const bool bApplyReturnStep)
{
	float NewStandard = SeasonalStandardTemperature;
	const FRobotTemperatureSourceState* Selected = nullptr;
	for (const TPair<FName, FRobotTemperatureSourceState>& Pair : TemperatureSources)
	{
		if (!Selected || Pair.Value.Priority > Selected->Priority
			|| (Pair.Value.Priority == Selected->Priority
				&& Pair.Value.SourceId.ToString() < Selected->SourceId.ToString()))
		{
			Selected = &Pair.Value;
		}
	}
	if (Selected)
	{
		bStandardTemperatureReturningToSeason = false;
		if (Selected->Mode == RobotAttributeSystemTags::TemperatureVolume_Fixed)
		{
			NewStandard = Selected->FixedTemperature;
		}
		else if (Selected->LevelTemperatures.IsValidIndex(Selected->CurrentLevel))
		{
			NewStandard = Selected->LevelTemperatures[Selected->CurrentLevel];
		}
	}
	else if (bStandardTemperatureReturningToSeason && bApplyReturnStep)
	{
		const float ReturnStep = StandardTemperatureReturnRatePerSecond * AttributeTickSeconds;
		NewStandard = CalculateTemperatureStep(StandardTemperature, SeasonalStandardTemperature,
			ReturnStep, ReturnStep);
		if (FMath::IsNearlyEqual(NewStandard, SeasonalStandardTemperature))
		{
			NewStandard = SeasonalStandardTemperature;
			bStandardTemperatureReturningToSeason = false;
		}
	}
	if (FMath::IsFinite(NewStandard) && !FMath::IsNearlyEqual(StandardTemperature, NewStandard))
	{
		StandardTemperature = NewStandard;
		OnRep_Temperature();
		if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	}
}

void URobotAbilitySystemComponent::Server_AttributeTick()
{
	if (GetOwnerRole() != ROLE_Authority) return;
	const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
	RefreshSeasonStandardTemperature();
	for (TPair<FName, FRobotTemperatureSourceState>& Pair : TemperatureSources)
	{
		if (Pair.Value.Mode == RobotAttributeSystemTags::TemperatureVolume_Growing
			&& Pair.Value.CurrentLevel + 1 < Pair.Value.LevelTemperatures.Num())
		{
			++Pair.Value.CurrentLevel;
		}
	}
	RefreshStandardTemperature(true);

	if (DeathState == ERobotDeathState::Alive || DeathState == ERobotDeathState::Immortal)
	{
		const TMap<FGameplayTag, float>* TotalAttributes = RobotAttributeContainer ? &RobotAttributeContainer->GetAllXAttribute() : nullptr;
		const bool bHasHeatDissipation = TotalAttributes && TotalAttributes->Contains(RobotAttributeTags::XAttrKey_Base_HeatDissipation);
		const bool bHasHeatRecovery = TotalAttributes && TotalAttributes->Contains(RobotAttributeTags::XAttrKey_Base_HeatRecovery);
		const float Dissipation = FMath::Max(0.0f, GetXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_HeatDissipation));
		const float Recovery = FMath::Max(0.0f, GetXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_HeatRecovery));
		const float DefaultCoolRate = Settings && FMath::IsFinite(Settings->DefaultHeatDissipationPerSecond) ? FMath::Max(0.0f, Settings->DefaultHeatDissipationPerSecond) : 0.2f;
		const float DefaultHeatRate = Settings && FMath::IsFinite(Settings->DefaultHeatRecoveryPerSecond) ? FMath::Max(0.0f, Settings->DefaultHeatRecoveryPerSecond) : 0.2f;
		const float CoolRate = bHasHeatDissipation ? Dissipation : DefaultCoolRate;
		const float HeatRate = bHasHeatRecovery ? Recovery : DefaultHeatRate;
		const float CoolStep = CoolRate * AttributeTickSeconds;
		const float HeatStep = HeatRate * AttributeTickSeconds;
		const float OldTemperature = CurrentTemperature;
		CurrentTemperature = CalculateTemperatureStep(
			CurrentTemperature, StandardTemperature, CoolStep, HeatStep);
		ProcessBuffs(AttributeTickSeconds);
		if (!FMath::IsNearlyEqual(OldTemperature, CurrentTemperature))
		{
			OnRep_Temperature();
			if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
		}

		const float BaseConsumption = GetXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_EnergyConsumption);
		const float ConsumptionPerSecond = FMath::Max(0.0f, BaseConsumption + GetTemperatureEnergyDeltaPerSecond());
		const float Consumption = ConsumptionPerSecond * AttributeTickSeconds;
		if (Consumption > 0.0f)
		{
			bool bTemporarilyBlocked = false;
			Server_ApplySingleAttributeDamage(RobotAttributeTags::XAttrKey_Base_EnergyCapacity,
				Consumption, bTemporarilyBlocked);
			if (bTemporarilyBlocked) QueueDeferredAttributeDamage(
				RobotAttributeTags::XAttrKey_Base_EnergyCapacity, Consumption);
		}
	}
}

float URobotAbilitySystemComponent::GetTemperatureOutputCoefficient() const
{
	return GetOutputCoefficientForTemperature(CurrentTemperature);
}

float URobotAbilitySystemComponent::GetOutputCoefficientForTemperature(const float Temperature) const
{
	if (const FRobotTemperatureLevelConfig* Config = FindTemperatureLevelConfig(Temperature))
	{
		return FMath::IsFinite(Config->OutputPowerCoefficient)
			? FMath::Max(0.0f, Config->OutputPowerCoefficient) : 1.0f;
	}
	return 1.0f;
}

float URobotAbilitySystemComponent::GetTemperatureEnergyDeltaPerSecond() const
{
	return GetEnergyDeltaForTemperature(CurrentTemperature);
}

float URobotAbilitySystemComponent::GetEnergyDeltaForTemperature(const float Temperature) const
{
	if (const FRobotTemperatureLevelConfig* Config = FindTemperatureLevelConfig(Temperature))
	{
		return FMath::IsFinite(Config->EnergyConsumptionDeltaPerSecond)
			? Config->EnergyConsumptionDeltaPerSecond : 0.0f;
	}
	return 0.0f;
}

const FRobotTemperatureLevelConfig* URobotAbilitySystemComponent::FindTemperatureLevelConfig(const float Temperature) const
{
	const FRobotTemperatureLevelConfig* Best = nullptr;
	for (const FRobotTemperatureLevelConfig& Config : TemperatureLevelOverrides)
	{
		if (FMath::IsFinite(Config.MinTemperature) && FMath::IsFinite(Config.MaxTemperature)
			&& FMath::IsFinite(Config.OutputPowerCoefficient)
			&& FMath::IsFinite(Config.EnergyConsumptionDeltaPerSecond)
			&& Config.OutputPowerCoefficient >= 0.0f
			&& Config.MinTemperature < Config.MaxTemperature && Temperature >= Config.MinTemperature
			&& Temperature < Config.MaxTemperature && (!Best || Config.Level > Best->Level))
		{
			Best = &Config;
		}
	}
	if (Best) return Best;
	const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
	return Settings ? Settings->FindTemperatureLevel(Temperature) : nullptr;
}

const FRobotBuffConfig* URobotAbilitySystemComponent::FindBuffConfig(const FGameplayTag BuffId) const
{
	if (!BuffId.IsValid()) return nullptr;
	const FRobotBuffConfig* Found = nullptr;
	for (const FRobotBuffConfig& Config : BuffOverrides)
	{
		if (Config.BuffId != BuffId) continue;
		if (Found || !URobotAttributeSystemSettings::IsBuffConfigValid(Config)) return nullptr;
		Found = &Config;
	}
	if (Found) return Found;
	const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
	return Settings ? Settings->FindBuff(BuffId) : nullptr;
}

float URobotAbilitySystemComponent::FindEnergyRecoveryPerItem(const FString& ItemId) const
{
	if (ItemId.IsEmpty()) return 0.0f;
	if (const float* OverrideValue = EnergyRecoveryItemOverrides.Find(ItemId))
	{
		return FMath::IsFinite(*OverrideValue) && *OverrideValue > 0.0f ? *OverrideValue : 0.0f;
	}
	const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
	const float* GlobalValue = Settings ? Settings->EnergyRecoveryItems.Find(ItemId) : nullptr;
	return GlobalValue && FMath::IsFinite(*GlobalValue) && *GlobalValue > 0.0f ? *GlobalValue : 0.0f;
}

void URobotAbilitySystemComponent::Server_AddTemperature(const float Delta)
{
	if (GetOwnerRole() != ROLE_Authority || !FMath::IsFinite(Delta)) return;
	const float NewTemperature = CurrentTemperature + Delta;
	if (!FMath::IsFinite(NewTemperature)) return;
	CurrentTemperature = NewTemperature;
	OnRep_Temperature();
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
}

void URobotAbilitySystemComponent::Server_EnterTemperatureSource(const FRobotTemperatureSourceState& Source)
{
	if (GetOwnerRole() != ROLE_Authority || Source.SourceId.IsNone()
		|| !RobotAttributeSystemTags::IsTemperatureVolumeMode(Source.Mode)
		|| !FMath::IsFinite(Source.FixedTemperature)
		|| (Source.Mode == RobotAttributeSystemTags::TemperatureVolume_Growing
			&& Source.LevelTemperatures.IsEmpty())) return;
	FRobotTemperatureSourceState Safe = Source;
	if (!FMath::IsFinite(Safe.ExitReturnRatePerSecond) || Safe.ExitReturnRatePerSecond <= 0.0f)
	{
		const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
		const float ConfiguredDefault = Settings ? Settings->DefaultStandardTemperatureReturnPerSecond : 0.2f;
		Safe.ExitReturnRatePerSecond = FMath::IsFinite(ConfiguredDefault)
			? FMath::Max(0.0001f, ConfiguredDefault) : 0.2f;
	}
	Safe.CurrentLevel = FMath::Clamp(Safe.CurrentLevel, 0, FMath::Max(0, Safe.LevelTemperatures.Num() - 1));
	Safe.LevelTemperatures.RemoveAll([](const float Value) { return !FMath::IsFinite(Value); });
	if (Safe.Mode == RobotAttributeSystemTags::TemperatureVolume_Growing
		&& Safe.LevelTemperatures.IsEmpty()) return;
	Safe.CurrentLevel = FMath::Clamp(Safe.CurrentLevel, 0, FMath::Max(0, Safe.LevelTemperatures.Num() - 1));
	TemperatureSources.Add(Safe.SourceId, MoveTemp(Safe));
	bStandardTemperatureReturningToSeason = false;
	RefreshStandardTemperature();
}

void URobotAbilitySystemComponent::Server_LeaveTemperatureSource(const FName SourceId)
{
	if (GetOwnerRole() != ROLE_Authority || SourceId.IsNone()) return;
	FRobotTemperatureSourceState RemovedSource;
	if (!TemperatureSources.RemoveAndCopyValue(SourceId, RemovedSource)) return;
	if (TemperatureSources.IsEmpty())
	{
		const URobotAttributeSystemSettings* Settings = URobotAttributeSystemSettings::Get();
		const float ConfiguredDefault = Settings ? Settings->DefaultStandardTemperatureReturnPerSecond : 0.2f;
		const float DefaultRate = FMath::IsFinite(ConfiguredDefault) ? FMath::Max(0.0001f, ConfiguredDefault) : 0.2f;
		StandardTemperatureReturnRatePerSecond = FMath::Max(0.0001f,
			FMath::IsFinite(RemovedSource.ExitReturnRatePerSecond)
			? RemovedSource.ExitReturnRatePerSecond : DefaultRate);
		bStandardTemperatureReturningToSeason = true;
	}
	else
	{
		RefreshStandardTemperature();
	}
}

int32 URobotAbilitySystemComponent::GetBuffResistanceLevel(const FGameplayTag Type) const
{
	int64 Result = 0;
	for (const TPair<FString, TMap<FGameplayTag, int32>>& Pair : MechanicalCoreResistanceStates)
	{
		Result += FMath::Max(0, Pair.Value.FindRef(Type));
	}
	return static_cast<int32>(FMath::Min<int64>(Result, MAX_int32));
}

int32 URobotAbilitySystemComponent::GetEffectiveBuffLevel(const FActiveRobotBuff& Buff) const
{
	return CalculateEffectiveBuffLevel(Buff.Level, GetBuffResistanceLevel(Buff.Type));
}

const FRobotBuffLevelConfig* URobotAbilitySystemComponent::GetBuffLevelConfig(const FActiveRobotBuff& Buff) const
{
	const FRobotBuffConfig* Config = FindBuffConfig(Buff.BuffId);
	const int32 EffectiveLevel = GetEffectiveBuffLevel(Buff);
	return Config ? Config->Levels.FindByPredicate([EffectiveLevel](const FRobotBuffLevelConfig& Level)
	{
		return Level.Level == EffectiveLevel;
	}) : nullptr;
}

bool URobotAbilitySystemComponent::Server_SetBuffSource(const FName SourceId, const FGameplayTag BuffId, const int32 Level, const bool bDecaying)
{
	if (GetOwnerRole() != ROLE_Authority || DeathState == ERobotDeathState::Death
		|| DeathState == ERobotDeathState::DBNO
		|| SourceId.IsNone() || !BuffId.IsValid()) return false;
	const FRobotBuffConfig* Config = FindBuffConfig(BuffId);
	if (!Config || Config->Levels.IsEmpty() || !RobotAttributeSystemTags::IsBuffType(Config->Type)
		|| !RobotAttributeSystemTags::IsBuffMode(Config->Mode)) return false;
	int32 MaxLevel = 1;
	for (const FRobotBuffLevelConfig& Item : Config->Levels) MaxLevel = FMath::Max(MaxLevel, Item.Level);
	FActiveRobotBuff* Existing = ActiveBuffs.FindByPredicate([SourceId, BuffId](const FActiveRobotBuff& Item) { return Item.SourceId == SourceId && Item.BuffId == BuffId; });
	FActiveRobotBuff& Buff = Existing ? *Existing : ActiveBuffs.AddDefaulted_GetRef();
	Buff.SourceId = SourceId;
	Buff.BuffId = BuffId;
	Buff.Type = Config->Type;
	const int32 RequestedLevel = Config->Mode == RobotAttributeSystemTags::BuffMode_Fixed ? Config->FixedLevel : (Level > 0 ? Level : 1);
	Buff.Level = FMath::Clamp(RequestedLevel, 1, FMath::Max(1, MaxLevel));
	Buff.bPermanent = Config->DurationSeconds <= 0.0f;
	Buff.RemainingSeconds = Buff.bPermanent ? 0.0f : Config->DurationSeconds;
	Buff.bDecaying = bDecaying;
	Buff.LevelElapsedSeconds = 0.0f;
	Buff.LevelChangeSecondsOverride = 0.0f;
	RefreshMovementFromBuffs();
	OnRep_ActiveBuffs();
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	return true;
}

bool URobotAbilitySystemComponent::Server_BeginBuffDecay(const FName SourceId, const FGameplayTag BuffId, const float LevelDownSeconds)
{
	if (GetOwnerRole() != ROLE_Authority || SourceId.IsNone() || !BuffId.IsValid()
		|| !FMath::IsFinite(LevelDownSeconds) || LevelDownSeconds <= 0.0f)
	{
		return false;
	}
	FActiveRobotBuff* Existing = ActiveBuffs.FindByPredicate([SourceId, BuffId](const FActiveRobotBuff& Item) { return Item.SourceId == SourceId && Item.BuffId == BuffId; });
	if (!Existing) return false;
	Existing->bDecaying = true;
	Existing->LevelElapsedSeconds = 0.0f;
	Existing->LevelChangeSecondsOverride = LevelDownSeconds;
	OnRep_ActiveBuffs();
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	return true;
}

bool URobotAbilitySystemComponent::Server_RemoveBuffSource(const FName SourceId, const FGameplayTag BuffId)
{
	if (GetOwnerRole() != ROLE_Authority) return false;
	const int32 Removed = ActiveBuffs.RemoveAll([SourceId, BuffId](const FActiveRobotBuff& Item) { return Item.SourceId == SourceId && (!BuffId.IsValid() || Item.BuffId == BuffId); });
	if (Removed > 0)
	{
		RefreshMovementFromBuffs();
		OnRep_ActiveBuffs();
		if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	}
	return Removed > 0;
}

bool URobotAbilitySystemComponent::HasBuffSource(const FName SourceId, const FGameplayTag BuffId) const
{
	return !SourceId.IsNone() && BuffId.IsValid() && ActiveBuffs.ContainsByPredicate(
		[SourceId, BuffId](const FActiveRobotBuff& Item)
		{
			return Item.SourceId == SourceId && Item.BuffId == BuffId;
		});
}

void URobotAbilitySystemComponent::ProcessBuffs(const float StepSeconds)
{
	bool bChanged = false;
	for (int32 Index = ActiveBuffs.Num() - 1; Index >= 0; --Index)
	{
		FActiveRobotBuff& Buff = ActiveBuffs[Index];
		const FRobotBuffConfig* Config = FindBuffConfig(Buff.BuffId);
		if (!Config)
		{
			ActiveBuffs.RemoveAtSwap(Index);
			bChanged = true;
			continue;
		}
		Buff.LevelElapsedSeconds += StepSeconds;
		bChanged = true;
		const float LevelSeconds = FMath::Max(0.1f, Buff.LevelChangeSecondsOverride > 0.0f ? Buff.LevelChangeSecondsOverride : Config->LevelChangeSeconds);
		if (Buff.LevelElapsedSeconds >= LevelSeconds)
		{
			const double RawLevelSteps = FMath::FloorToDouble(static_cast<double>(Buff.LevelElapsedSeconds) / static_cast<double>(LevelSeconds));
			const int64 LevelSteps = RawLevelSteps >= static_cast<double>(MAX_int32) ? MAX_int32 : FMath::Max<int64>(1, static_cast<int64>(RawLevelSteps));
			Buff.LevelElapsedSeconds = FMath::Fmod(Buff.LevelElapsedSeconds, LevelSeconds);
			if (Buff.bDecaying)
			{
				Buff.Level = static_cast<int32>(FMath::Max<int64>(0,
					static_cast<int64>(Buff.Level) - LevelSteps));
				bChanged = true;
			}
			else if (Config->Mode == RobotAttributeSystemTags::BuffMode_Growing)
			{
				int32 MaxLevel = 1;
				for (const FRobotBuffLevelConfig& Item : Config->Levels) MaxLevel = FMath::Max(MaxLevel, Item.Level);
				const int32 NewLevel = static_cast<int32>(FMath::Min<int64>(MaxLevel, static_cast<int64>(Buff.Level) + LevelSteps));
				bChanged |= NewLevel != Buff.Level;
				Buff.Level = NewLevel;
			}
		}
		if (Buff.Level <= 0)
		{
			ActiveBuffs.RemoveAtSwap(Index);
			bChanged = true;
			continue;
		}
		const FRobotBuffLevelConfig* Level = GetBuffLevelConfig(Buff);
		// 抗性等级大于等于 Buff 等级时本周期不产生效果，但有限持续时间仍正常推进。
		if (Level && Buff.Type == RobotAttributeSystemTags::BuffType_ArmorCorrosion)
		{
			bool bTemporarilyBlocked = false;
			const float BuffDamage = FMath::Max(0.0f, Level->ValuePerSecond) * StepSeconds;
			Server_ApplySingleAttributeDamage(RobotAttributeTags::XAttrKey_Base_Armor,
				BuffDamage, bTemporarilyBlocked);
			if (bTemporarilyBlocked)
			{
				QueueDeferredAttributeDamage(RobotAttributeTags::XAttrKey_Base_Armor, BuffDamage);
			}
		}
		else if (Level && Buff.Type == RobotAttributeSystemTags::BuffType_InsulationCorrosion)
		{
			bool bTemporarilyBlocked = false;
			const float BuffDamage = FMath::Max(0.0f, Level->ValuePerSecond) * StepSeconds;
			Server_ApplySingleAttributeDamage(RobotAttributeTags::XAttrKey_Base_Insulation,
				BuffDamage, bTemporarilyBlocked);
			if (bTemporarilyBlocked)
			{
				QueueDeferredAttributeDamage(RobotAttributeTags::XAttrKey_Base_Insulation, BuffDamage);
			}
		}
		else if (Level && Buff.Type == RobotAttributeSystemTags::BuffType_Cold)
		{
			if (CurrentTemperature > Level->TargetTemperature)
			{
				CurrentTemperature = FMath::Max(Level->TargetTemperature,
					CurrentTemperature - FMath::Max(0.0f, Level->ValuePerSecond) * StepSeconds);
			}
		}
		else if (Level && Buff.Type == RobotAttributeSystemTags::BuffType_Overheat)
		{
			if (CurrentTemperature < Level->TargetTemperature)
			{
				CurrentTemperature = FMath::Min(Level->TargetTemperature,
					CurrentTemperature + FMath::Max(0.0f, Level->ValuePerSecond) * StepSeconds);
			}
		}
		// 有限 Buff 在本周期效果结算后再扣持续时间，持续一个 Tick 的 Buff 至少生效一次。
		if (!Buff.bPermanent)
		{
			Buff.RemainingSeconds -= StepSeconds;
			if (Buff.RemainingSeconds <= 0.0f)
			{
				ActiveBuffs.RemoveAtSwap(Index);
				bChanged = true;
			}
		}
	}
	RefreshMovementFromBuffs();
	if (bChanged)
	{
		OnRep_ActiveBuffs();
		if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	}
}

void URobotAbilitySystemComponent::RefreshMovementFromBuffs()
{
	ARobotCharacter* Character = Cast<ARobotCharacter>(GetAvatarActor());
	if (!Character || !Character->GetCharacterMovement()) return;
	const FGameplayTag& MoveSpeedAttribute = RobotAttributeTags::XAttrKey_Base_MoveSpeed;
	const float Configured = GetXAttr_Implementation(MoveSpeedAttribute);
	const bool bHasConfiguredMoveSpeed = RobotAttributeContainer && RobotAttributeContainer->GetAllXAttribute().Contains(MoveSpeedAttribute);
	if (bHasConfiguredMoveSpeed)
	{
		BaseMoveSpeedWithoutBuff = FMath::Max(0.0f, Configured);
	}
	else if (BaseMoveSpeedWithoutBuff <= 0.0f)
	{
		BaseMoveSpeedWithoutBuff = Character->GetCharacterMovement()->MaxWalkSpeed;
	}
	float Delta = 0.0f;
	for (const FActiveRobotBuff& Buff : ActiveBuffs)
	{
		if (Buff.Type != RobotAttributeSystemTags::BuffType_Slow
			&& Buff.Type != RobotAttributeSystemTags::BuffType_SpeedUp) continue;
		if (const FRobotBuffLevelConfig* Level = GetBuffLevelConfig(Buff)) Delta += Level->MoveSpeedDelta;
	}
	const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner());
	const URobotTalentTreeComponent* TalentTree = PlayerState ? PlayerState->GetTalentTreeComponent() : nullptr;
	const UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const float TalentSpeedBonus = TalentTree ? TalentTree->GetMoveSpeedBonus() : 0.0f;
	const float LoadMultiplier = Inventory ? Inventory->GetLoadMoveSpeedMultiplier() : 1.0f;
	Character->GetCharacterMovement()->MaxWalkSpeed = FMath::Max(0.0f,
		(BaseMoveSpeedWithoutBuff + TalentSpeedBonus + Delta) * FMath::Max(0.0f, LoadMultiplier));
}

void URobotAbilitySystemComponent::ClearBuffsOnDeath()
{
	ActiveBuffs.Reset();
	RefreshMovementFromBuffs();
	OnRep_ActiveBuffs();
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
}

FGameplayTag URobotAbilitySystemComponent::ResolveDeathReason()
{
	if (GetCurrentXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_Core) <= 0.0f)
		return RobotAttributeSystemTags::DeathReason_CoreDepleted;
	if (GetCurrentXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_Structure) <= 0.0f)
		return RobotAttributeSystemTags::DeathReason_StructureDepleted;
	if (GetCurrentXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_EnergyCapacity) <= 0.0f)
		return RobotAttributeSystemTags::DeathReason_EnergyDepleted;
	return FGameplayTag();
}

void URobotAbilitySystemComponent::QueueDeferredDamage(const FGameplayTag DamageType, const float Damage, AActor* InstigatorActor)
{
	if (GetOwnerRole() != ROLE_Authority || !DamageType.IsValid()
		|| !FMath::IsFinite(Damage) || Damage <= 0.0f || !CanPerformGameplayActions())
	{
		return;
	}
	FDeferredRobotDamage* Existing = DeferredDamageQueue.FindByPredicate([DamageType, InstigatorActor](const FDeferredRobotDamage& Item) { return Item.DamageType == DamageType && Item.InstigatorActor.Get() == InstigatorActor; });
	if (!Existing && DeferredDamageQueue.Num() >= 256)
	{
		Existing = DeferredDamageQueue.FindByPredicate([DamageType](const FDeferredRobotDamage& Item)
		{
			return Item.DamageType == DamageType;
		});
	}
	if (Existing)
	{
		Existing->Damage = static_cast<float>(FMath::Min<double>(MAX_flt,
			static_cast<double>(Existing->Damage) + static_cast<double>(Damage)));
	}
	else if (DeferredDamageQueue.Num() < 256)
	{
		FDeferredRobotDamage& Pending = DeferredDamageQueue.AddDefaulted_GetRef();
		Pending.DamageType = DamageType;
		Pending.Damage = Damage;
		Pending.InstigatorActor = InstigatorActor;
	}
	if (GetWorld() && !GetWorld()->GetTimerManager().IsTimerActive(DeferredDamageRetryTimer))
	{
		GetWorld()->GetTimerManager().SetTimer(DeferredDamageRetryTimer, this,
			&URobotAbilitySystemComponent::RetryDeferredDamage, 0.1f, false);
	}
}

void URobotAbilitySystemComponent::QueueDeferredAttributeDamage(const FGameplayTag Attribute, const float Damage)
{
	if (GetOwnerRole() != ROLE_Authority || !Attribute.IsValid()
		|| !FMath::IsFinite(Damage) || Damage <= 0.0f || !CanPerformGameplayActions())
	{
		return;
	}
	FDeferredRobotAttributeDamage* Existing = DeferredAttributeDamageQueue.FindByPredicate([Attribute](const FDeferredRobotAttributeDamage& Item) { return Item.Attribute == Attribute; });
	if (Existing)
	{
		Existing->Damage = static_cast<float>(FMath::Min<double>(MAX_flt,
			static_cast<double>(Existing->Damage) + static_cast<double>(Damage)));
	}
	else
	{
		FDeferredRobotAttributeDamage& Pending = DeferredAttributeDamageQueue.AddDefaulted_GetRef();
		Pending.Attribute = Attribute;
		Pending.Damage = Damage;
	}
	if (GetWorld() && !GetWorld()->GetTimerManager().IsTimerActive(DeferredDamageRetryTimer))
	{
		GetWorld()->GetTimerManager().SetTimer(DeferredDamageRetryTimer, this,
			&URobotAbilitySystemComponent::RetryDeferredDamage, 0.1f, false);
	}
}

void URobotAbilitySystemComponent::RetryDeferredDamage()
{
	if (GetOwnerRole() != ROLE_Authority || !CanPerformGameplayActions())
	{
		ClearDeferredDamage();
		return;
	}
	TArray<FDeferredRobotDamage> DamageQueue = MoveTemp(DeferredDamageQueue);
	TArray<FDeferredRobotAttributeDamage> AttributeQueue = MoveTemp(DeferredAttributeDamageQueue);
	DeferredDamageQueue.Reset();
	DeferredAttributeDamageQueue.Reset();
	for (const FDeferredRobotDamage& Pending : DamageQueue)
	{
		if (!CanPerformGameplayActions()) break;
		Server_ApplyDamage(Pending.DamageType, Pending.Damage, Pending.InstigatorActor.Get());
	}
	for (const FDeferredRobotAttributeDamage& Pending : AttributeQueue)
	{
		if (!CanPerformGameplayActions()) break;
		bool bTemporarilyBlocked = false;
		Server_ApplySingleAttributeDamage(Pending.Attribute, Pending.Damage, bTemporarilyBlocked);
		if (bTemporarilyBlocked)
		{
			QueueDeferredAttributeDamage(Pending.Attribute, Pending.Damage);
		}
	}
	if (GetWorld() && (!DeferredDamageQueue.IsEmpty() || !DeferredAttributeDamageQueue.IsEmpty())
		&& !GetWorld()->GetTimerManager().IsTimerActive(DeferredDamageRetryTimer))
	{
		GetWorld()->GetTimerManager().SetTimer(DeferredDamageRetryTimer, this,
			&URobotAbilitySystemComponent::RetryDeferredDamage, 0.1f, false);
	}
}

void URobotAbilitySystemComponent::ClearDeferredDamage()
{
	DeferredDamageQueue.Reset();
	DeferredAttributeDamageQueue.Reset();
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(DeferredDamageRetryTimer);
}

float URobotAbilitySystemComponent::Server_ApplySingleAttributeDamage(const FGameplayTag Attribute, const float Damage, bool& bOutTemporarilyBlocked)
{
	bOutTemporarilyBlocked = false;
	if (GetOwnerRole() != ROLE_Authority || !Attribute.IsValid()
		|| !FMath::IsFinite(Damage) || Damage <= 0.0f)
	{
		return 0.0f;
	}
	const float TotalBeforeDamage = FMath::Max(0.0f, GetCurrentXAttr_Implementation(Attribute));
	const float Requested = FMath::Min(TotalBeforeDamage, Damage);
	if (Requested <= UE_KINDA_SMALL_NUMBER) return 0.0f;
	const float CoreTotal = MechanicalCoreListAttributeContainer
		? UAttributeContainer::GetAttrValue(MechanicalCoreListAttributeContainer->GetAllXAttribute(), Attribute) : 0.0f;
	const float CoreRequested = FMath::Min(Requested, CoreTotal);
	float CoreApplied = 0.0f;
	bool bCoreHandled = CoreRequested <= UE_KINDA_SMALL_NUMBER;
	const bool bWasSuppressingDeathEvaluation = bSuppressAutomaticDeathEvaluation;
	bSuppressAutomaticDeathEvaluation = true;
	if (CoreRequested > UE_KINDA_SMALL_NUMBER)
	{
		if (const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner()))
		{
			if (UMechanicalCoreSubsystem* MechanicalCore = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr)
			{
				bCoreHandled = MechanicalCore->Server_ApplyAttributeDamage(PlayerState->GetUniqueId(),
					Attribute, CoreRequested, CoreApplied, bOutTemporarilyBlocked);
			}
		}
	}
	if (bOutTemporarilyBlocked || !bCoreHandled)
	{
		bOutTemporarilyBlocked = true;
		bSuppressAutomaticDeathEvaluation = bWasSuppressingDeathEvaluation;
		return 0.0f;
	}
	CoreApplied = FMath::Clamp(CoreApplied, 0.0f, CoreRequested);
	const float DirectRequested = FMath::Max(0.0f, Requested - CoreApplied);
	float DirectApplied = 0.0f;
	if (DirectRequested > UE_KINDA_SMALL_NUMBER)
	{
		const float PlayerBaseCurrent = GetPlayerBaseAttributeValue(Attribute);
		DirectApplied = FMath::Min(PlayerBaseCurrent, DirectRequested);
		if (DirectApplied > 0.0f)
		{
			Server_SetPlayerBaseAttribute(Attribute, PlayerBaseCurrent - DirectApplied);
		}
	}
	bSuppressAutomaticDeathEvaluation = bWasSuppressingDeathEvaluation;
	if (!bWasSuppressingDeathEvaluation) EvaluateDeathAfterAttributeChange(Attribute);
	return CoreApplied + DirectApplied;
}

float URobotAbilitySystemComponent::Server_ApplyDamage(const FGameplayTag DamageType, const float Damage, AActor* InstigatorActor)
{
	if (GetOwnerRole() != ROLE_Authority || !FMath::IsFinite(Damage) || Damage <= 0.0f
		|| DeathState == ERobotDeathState::Death || DeathState == ERobotDeathState::DBNO
		|| IsDamageImmune()) return 0.0f;
	float Remaining = Damage;
	float Applied = 0.0f;
	bool bTemporarilyBlocked = false;
	const auto Consume = [this, &Remaining, &Applied, &bTemporarilyBlocked](const FGameplayTag& Attribute)
	{
		bool bAttributeBlocked = false;
		const float Amount = Server_ApplySingleAttributeDamage(Attribute, Remaining, bAttributeBlocked);
		bTemporarilyBlocked |= bAttributeBlocked;
		if (Amount > 0.0f)
		{
			Remaining -= Amount;
			Applied += Amount;
		}
	};
	FGameplayTag PrimaryAttribute;
	FGameplayTag SecondaryAttribute;
	if (!ResolveDamageAttributeOrder(DamageType, PrimaryAttribute, SecondaryAttribute)) return 0.0f;
	bSuppressAutomaticDeathEvaluation = true;
	Consume(PrimaryAttribute);
	if (!bTemporarilyBlocked && SecondaryAttribute.IsValid() && Remaining > 0.0f) Consume(SecondaryAttribute);
	bSuppressAutomaticDeathEvaluation = false;
	if (bTemporarilyBlocked && Remaining > UE_KINDA_SMALL_NUMBER)
	{
		QueueDeferredDamage(DamageType, Remaining, InstigatorActor);
	}
	if (Applied > UE_KINDA_SMALL_NUMBER)
	{
		LastDamageEvent.Sequence = ++DamageSequence;
		LastDamageEvent.DamageType = DamageType;
		LastDamageEvent.RequestedDamage = Damage;
		LastDamageEvent.AppliedDamage = Applied;
		LastDamageEvent.Instigator = InstigatorActor;
		Multicast_DamageSynchronized(LastDamageEvent);
	}
	DeathReason = ResolveDeathReason();
	if (DeathReason.IsValid()) StartDie_Implementation();
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	return Applied;
}

void URobotAbilitySystemComponent::Server_ApplyDamageTypes(const FGameplayTagContainer& DamageTypes, const float BasePower, AActor* InstigatorActor)
{
	if (!FMath::IsFinite(BasePower) || BasePower <= 0.0f) return;
	float EffectivePower = BasePower;
	if (const IAbilitySystemInterface* SourceInterface = Cast<IAbilitySystemInterface>(InstigatorActor))
	{
		if (const URobotAbilitySystemComponent* SourceASC = Cast<URobotAbilitySystemComponent>(SourceInterface->GetAbilitySystemComponent()))
		{
			EffectivePower *= SourceASC->GetTemperatureOutputCoefficient();
		}
	}
	if (!FMath::IsFinite(EffectivePower) || EffectivePower <= 0.0f) return;
	for (const FGameplayTag& Type : DamageTypes)
	{
		Server_ApplyDamage(Type, EffectivePower, InstigatorActor);
		if (DeathState == ERobotDeathState::Death || DeathState == ERobotDeathState::DBNO) break;
	}
}

bool URobotAbilitySystemComponent::Server_UseEnergyRecoveryItem(const FString& ItemId, const int64 Count)
{
	if (GetOwnerRole() != ROLE_Authority || ItemId.IsEmpty() || Count <= 0
		|| (DeathState != ERobotDeathState::Alive && DeathState != ERobotDeathState::Immortal)
		|| bEnergyRecoveryPending) return false;
	const float PerItem = FindEnergyRecoveryPerItem(ItemId);
	ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner());
	UInventoryComponent* Inventory = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	UInventorySubsystem* InventorySubsystem = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!FMath::IsFinite(PerItem) || PerItem <= 0.0f || !Inventory || !InventorySubsystem
		|| !PlayerState || !PlayerState->GetUniqueId().IsValid()) return false;
	const float MaxEnergy = GetPlayerBaseAttributeLimit(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
	const float CurrentEnergy = GetPlayerBaseAttributeValue(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
	if (MaxEnergy <= 0.0f || CurrentEnergy >= MaxEnergy) return false;
	const double RecoveryDouble = static_cast<double>(PerItem) * static_cast<double>(Count);
	if (!FMath::IsFinite(RecoveryDouble) || RecoveryDouble <= 0.0) return false;
	if (Inventory->Server_GetItemCount(ItemId) < Count) return false;
	TArray<FItemData> OriginalItems;
	Inventory->Server_GetItems(OriginalItems);
	const float NewEnergy = FMath::Min(MaxEnergy, CurrentEnergy + static_cast<float>(FMath::Min<double>(RecoveryDouble, MAX_flt)));
	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const FString RecoveryTransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	FItemData RecoveryItemChange;
	RecoveryItemChange.Slot = INDEX_NONE;
	RecoveryItemChange.ItemId = ItemId;
	RecoveryItemChange.Count = -Count;
	TArray<FItemData> RecoveryItemChanges;
	RecoveryItemChanges.Add(RecoveryItemChange);
	bEnergyRecoveryPending = true;
	const TWeakObjectPtr<URobotAbilitySystemComponent> WeakThis(this);
	const TWeakObjectPtr<UInventorySubsystem> WeakInventorySubsystem(InventorySubsystem);
	InventorySubsystem->BeginRecoveryItemTransaction(UserId, RecoveryTransactionId, UserId, OriginalItems,
		[WeakThis, WeakInventorySubsystem, UserId, RecoveryTransactionId, RecoveryItemChanges, OriginalItems,
			CurrentEnergy, NewEnergy](const bool bPrepared)
	{
		URobotAbilitySystemComponent* PreparingASC = WeakThis.Get();
		UInventorySubsystem* PreparedInventory = WeakInventorySubsystem.Get();
		if (!bPrepared || !PreparingASC || !PreparedInventory)
		{
			if (PreparingASC) PreparingASC->bEnergyRecoveryPending = false;
			return;
		}
		PreparedInventory->ApplyInventoryBatchTransaction(UserId, RecoveryTransactionId, RecoveryItemChanges,
		[WeakThis, WeakInventorySubsystem, UserId, RecoveryTransactionId, OriginalItems,
			CurrentEnergy, NewEnergy](const bool bSaved)
	{
		URobotAbilitySystemComponent* ASC = WeakThis.Get();
		if (!bSaved || !ASC || (ASC->DeathState != ERobotDeathState::Alive
			&& ASC->DeathState != ERobotDeathState::Immortal))
		{
			if (ASC) ASC->bEnergyRecoveryPending = false;
			if (WeakInventorySubsystem.IsValid())
			{
				WeakInventorySubsystem->RollbackRecoveryItemTransaction(UserId,
					RecoveryTransactionId, OriginalItems, FRobotWriteSaveCallback());
			}
			return;
		}
		ASC->Server_SetPlayerBaseAttribute(RobotAttributeTags::XAttrKey_Base_EnergyCapacity, NewEnergy);
		const ARobotPlayerState* State = Cast<ARobotPlayerState>(ASC->GetOwner());
		UPlayerDataSubsystem* PlayerData = ASC->GetWorld() && ASC->GetWorld()->GetGameInstance() ? ASC->GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>() : nullptr;
		if (!State || !PlayerData)
		{
			ASC->Server_SetPlayerBaseAttribute(RobotAttributeTags::XAttrKey_Base_EnergyCapacity, CurrentEnergy);
			ASC->bEnergyRecoveryPending = false;
			if (WeakInventorySubsystem.IsValid())
			{
				WeakInventorySubsystem->RollbackRecoveryItemTransaction(UserId,
					RecoveryTransactionId, OriginalItems, FRobotWriteSaveCallback());
			}
			return;
		}
		const float AppliedRecovery = FMath::Max(0.0f, NewEnergy - CurrentEnergy);
		PlayerData->Server_SaveRuntimeDataWithRecoveryReceipt(State->GetUniqueId(), RecoveryTransactionId,
			[WeakThis, WeakInventorySubsystem, UserId, RecoveryTransactionId, OriginalItems,
				AppliedRecovery](const bool bRuntimeSaved)
		{
			if (URobotAbilitySystemComponent* CurrentASC = WeakThis.Get())
			{
				CurrentASC->bEnergyRecoveryPending = false;
				if (!bRuntimeSaved)
				{
					if (CurrentASC->GetWorld() && CurrentASC->GetWorld()->GetGameInstance())
					{
						if (UPlayerDataSubsystem* CurrentPlayerData = CurrentASC->GetWorld()->GetGameInstance()
							->GetSubsystem<UPlayerDataSubsystem>())
						{
							CurrentPlayerData->RemoveRecoveryItemTransactionReceipt(UserId,
								RecoveryTransactionId);
						}
					}
					const float CurrentValue = CurrentASC->GetPlayerBaseAttributeValue(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
					CurrentASC->Server_SetPlayerBaseAttribute(RobotAttributeTags::XAttrKey_Base_EnergyCapacity,
						FMath::Max(0.0f, CurrentValue - AppliedRecovery));
				}
			}
			if (!WeakInventorySubsystem.IsValid()) return;
			if (bRuntimeSaved)
			{
				WeakInventorySubsystem->CompleteRecoveryItemTransaction(UserId, RecoveryTransactionId);
			}
			else
			{
				WeakInventorySubsystem->RollbackRecoveryItemTransaction(UserId,
					RecoveryTransactionId, OriginalItems, FRobotWriteSaveCallback());
			}
		});
	});
	});
	return true;
}

bool URobotAbilitySystemComponent::CheckDie_Implementation()
{
	if (DeathState == ERobotDeathState::Immortal)
	{
		return false;
	}
	if (!bVitalAttributesInitialized)
	{
		return false;
	}
	return IsVitalStateDepleted(GetTotalEnergyCapacity_Implementation(), GetCurrentXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_Core), GetCurrentXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_Structure));
}

bool URobotAbilitySystemComponent::IsVitalStateDepleted(const float Energy, const float Core, const float Structure)
{
	return Energy <= 0.0f || Core <= 0.0f || Structure <= 0.0f;
}

bool URobotAbilitySystemComponent::ShouldEnterNearDeathForReason(const FGameplayTag InDeathReason)
{
	return InDeathReason == RobotAttributeSystemTags::DeathReason_EnergyDepleted;
}

bool URobotAbilitySystemComponent::ResolveDamageAttributeOrder(const FGameplayTag DamageType, FGameplayTag& PrimaryAttribute, FGameplayTag& SecondaryAttribute)
{
	PrimaryAttribute = FGameplayTag();
	SecondaryAttribute = FGameplayTag();
	if (DamageType == RobotDamageTags::DamageType_Core)
	{
		PrimaryAttribute = RobotAttributeTags::XAttrKey_Base_Insulation;
		SecondaryAttribute = RobotAttributeTags::XAttrKey_Base_Core;
	}
	else if (DamageType == RobotDamageTags::DamageType_Structure)
	{
		PrimaryAttribute = RobotAttributeTags::XAttrKey_Base_Armor;
		SecondaryAttribute = RobotAttributeTags::XAttrKey_Base_Structure;
	}
	else if (DamageType == RobotDamageTags::DamageType_Energy)
	{
		PrimaryAttribute = RobotAttributeTags::XAttrKey_Base_EnergyCapacity;
	}
	return PrimaryAttribute.IsValid();
}

int32 URobotAbilitySystemComponent::CalculateEffectiveBuffLevel(const int32 BuffLevel, const int32 ResistanceLevel)
{
	return FMath::Max(0, BuffLevel - FMath::Max(0, ResistanceLevel));
}

float URobotAbilitySystemComponent::CalculateTemperatureStep(const float Current, const float Standard, const float CoolingStep, const float HeatingStep)
{
	if (!FMath::IsFinite(Current) || !FMath::IsFinite(Standard)) return Current;
	if (Current > Standard) return FMath::Max(Standard, Current - FMath::Max(0.0f, CoolingStep));
	if (Current < Standard) return FMath::Min(Standard, Current + FMath::Max(0.0f, HeatingStep));
	return Current;
}

float URobotAbilitySystemComponent::GetNearDeathRemainingSeconds() const
{
	if (DeathState != ERobotDeathState::DBNO || NearDeathEndServerTime <= 0.0f || !GetWorld())
	{
		return 0.0f;
	}
	const AGameStateBase* GameState = GetWorld()->GetGameState();
	const float ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
	return FMath::Max(0.0f, NearDeathEndServerTime - ServerTime);
}

bool URobotAbilitySystemComponent::Server_RestoreNearDeathCountdown(const float RemainingSeconds)
{
	if (GetOwnerRole() != ROLE_Authority || !FMath::IsFinite(RemainingSeconds) || RemainingSeconds < 0.0f)
	{
		return false;
	}
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(NearDeathTimer);
	NearDeathEndServerTime = 0.0f;
	if (DeathState != ERobotDeathState::DBNO)
	{
		return FMath::IsNearlyZero(RemainingSeconds);
	}
	if (RemainingSeconds <= UE_KINDA_SMALL_NUMBER)
	{
		FinalizeDeath();
		return true;
	}
	const AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	const float ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f);
	NearDeathEndServerTime = ServerTime + RemainingSeconds;
	GetWorld()->GetTimerManager().SetTimer(NearDeathTimer, this,
		&URobotAbilitySystemComponent::HandleNearDeathExpired, RemainingSeconds, false);
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
	return true;
}

void URobotAbilitySystemComponent::EnterNearDeath()
{
	if (GetOwnerRole() != ROLE_Authority || DeathState == ERobotDeathState::Death
		|| DeathState == ERobotDeathState::DBNO || DeathState == ERobotDeathState::Immortal)
	{
		return;
	}
	const float Duration = FMath::IsFinite(ReviveConfig.NearDeathDurationSeconds) ? ReviveConfig.NearDeathDurationSeconds : 0.0f;
	if (Duration <= 0.0f)
	{
		FinalizeDeath();
		return;
	}
	DeathReason = RobotAttributeSystemTags::DeathReason_EnergyDepleted;
	DeathState = ERobotDeathState::DBNO;
	ClearDeferredDamage();
	CancelAllAbilities();
	Server_AddDamageImmunitySource(DeathStateDamageImmunitySource);
	const AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	const float ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f);
	NearDeathEndServerTime = ServerTime + Duration;
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().SetTimer(NearDeathTimer, this,
			&URobotAbilitySystemComponent::HandleNearDeathExpired, Duration, false);
	}
	RefreshAvatarDeathPresentation();
	if (const ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner()))
	{
		if (UPlayerDataSubsystem* PlayerData = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>() : nullptr)
		{
			PlayerData->Server_SaveRuntimeData(PlayerState->GetUniqueId());
		}
	}
	if (AActor* AbilityOwner = GetOwner()) AbilityOwner->ForceNetUpdate();
}

void URobotAbilitySystemComponent::HandleNearDeathExpired()
{
	if (GetOwnerRole() == ROLE_Authority && DeathState == ERobotDeathState::DBNO)
	{
		FinalizeDeath();
	}
}

void URobotAbilitySystemComponent::FinalizeDeath(const TFunction<void(bool, bool)>& Completion)
{
	if (GetOwnerRole() != ROLE_Authority || DeathState == ERobotDeathState::Death
		|| DeathState == ERobotDeathState::Immortal)
	{
		if (Completion) Completion(DeathState == ERobotDeathState::Death, false);
		return;
	}
	bool bDeathAbilityActivated = false;
	const FGameplayTag ResolvedDeathReason = ResolveDeathReason();
	if (RobotAttributeSystemTags::IsDeathReason(ResolvedDeathReason))
	{
		DeathReason = ResolvedDeathReason;
	}
	if (!RobotAttributeSystemTags::IsDeathReason(DeathReason))
	{
		UE_LOG(LogRobot, Warning, TEXT("拒绝进入死亡状态：三项生命属性均未耗尽。Owner=%s"),
			*GetNameSafe(GetOwner()));
		if (Completion) Completion(false, true);
		return;
	}
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(NearDeathTimer);
	NearDeathEndServerTime = 0.0f;
	ClearBuffsOnDeath();
	ClearDeferredDamage();
	CancelAllAbilities();
	if (FGameplayAbilitySpec* FoundSpec = FindAbilitySpecFromClass(DieAbility))
	{
		bDeathAbilityActivated = TryActivateAbility(FoundSpec->Handle, false);
	}
	DeathState = ERobotDeathState::Death;
	Server_AddDamageImmunitySource(DeathStateDamageImmunitySource);
	RefreshAvatarDeathPresentation();
	if (ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(GetOwner()))
	{
		PlayerState->HandleServerDeath(true, Completion);
	}
	else if (Completion)
	{
		Completion(false, true);
	}
	if (AActor* AbilityOwner = GetOwner())
	{
		AbilityOwner->ForceNetUpdate();
	}
	if (!bDeathAbilityActivated)
	{
		UE_LOG(LogRobot, Warning, TEXT("角色已进入权威死亡状态，但死亡表现 Ability 未配置或激活失败。Owner=%s"),
			*GetNameSafe(GetOwner()));
	}
	else
	{
		UE_LOG(LogRobot, Log, TEXT("角色死亡"));
	}
}

void URobotAbilitySystemComponent::StartDie_Implementation()
{
	if (GetOwnerRole() != ROLE_Authority || DeathState == ERobotDeathState::Death
		|| DeathState == ERobotDeathState::DBNO || DeathState == ERobotDeathState::Immortal)
	{
		return;
	}
	const FGameplayTag ResolvedDeathReason = ResolveDeathReason();
	if (!RobotAttributeSystemTags::IsDeathReason(ResolvedDeathReason))
	{
		return;
	}
	DeathReason = ResolvedDeathReason;
	if (ShouldEnterNearDeathForReason(DeathReason))
	{
		EnterNearDeath();
	}
	else
	{
		FinalizeDeath();
	}
}

void URobotAbilitySystemComponent::StartHitEffect_Implementation()
{
	if (!CanPerformGameplayActions()) return;
	if (FGameplayAbilitySpec* FoundSpec = FindAbilitySpecFromClass(HitEffectAbility))
	{
		if (TryActivateAbility(FoundSpec->Handle, false))
		{
			UE_LOG(LogRobot, Log, TEXT("角色被击中"));
		}
	}
}

float URobotAbilitySystemComponent::GetTotalEnergyCapacity_Implementation()
{
	return GetCurrentXAttr_Implementation(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
}

void URobotAbilitySystemComponent::Server_SetTotalEnergyCapacity_Implementation(float EnergyCapacity)
{
	if (GetOwnerRole() != ROLE_Authority || !FMath::IsFinite(EnergyCapacity))
	{
		return;
	}
	const FGameplayTag EnergyAttribute = RobotAttributeTags::XAttrKey_Base_EnergyCapacity;
	const float CurrentTotal = GetTotalEnergyCapacity_Implementation();
	EnergyCapacity = FMath::Max(0.0f, EnergyCapacity);
	if (EnergyCapacity < CurrentTotal)
	{
		bool bTemporarilyBlocked = false;
		const float RequestedDamage = CurrentTotal - EnergyCapacity;
		Server_ApplySingleAttributeDamage(EnergyAttribute, RequestedDamage, bTemporarilyBlocked);
		if (bTemporarilyBlocked) QueueDeferredAttributeDamage(EnergyAttribute, RequestedDamage);
		return;
	}
	if (EnergyCapacity > CurrentTotal)
	{
		const float BaseCurrent = GetPlayerBaseAttributeValue(EnergyAttribute);
		const float BaseLimit = GetPlayerBaseAttributeLimit(EnergyAttribute);
		Server_SetPlayerBaseAttribute(EnergyAttribute,
			FMath::Min(BaseLimit, BaseCurrent + EnergyCapacity - CurrentTotal));
	}
}

void URobotAbilitySystemComponent::Client_NotifyAbilityFailed_Implementation(const UGameplayAbility* Ability, const FGameplayTagContainer& FailureReason)
{
	HandleAbilityFailed(Ability, FailureReason);
}

