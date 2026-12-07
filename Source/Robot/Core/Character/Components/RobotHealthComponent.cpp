// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotHealthComponent.h"

#include "Robot/RobotGameplayTags.h"
#include "Robot/RobotLogChannels.h"
#include "Robot/Core/Character/RobotDeathState.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"


// Sets default values for this component's properties
URobotHealthComponent::URobotHealthComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.bCanEverTick = false;

	SetIsReplicatedByDefault(false);
	AbilitySystemComponent = nullptr;
	ObservedDeathState = ERobotDeathState::Alive;
}

void URobotHealthComponent::ClearGameplayTags()
{
	if (AbilitySystemComponent)
	{
		AbilitySystemComponent->SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dying, 0);
		AbilitySystemComponent->SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dead, 0);
	}
}

void URobotHealthComponent::HandleDeathStateChanged(const ERobotDeathState NewDeathState)
{
	const ERobotDeathState OldDeathState = ObservedDeathState;
	if (OldDeathState == NewDeathState)
	{
		if (AbilitySystemComponent)
		{
			AbilitySystemComponent->SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dying,
				NewDeathState == ERobotDeathState::DBNO || NewDeathState == ERobotDeathState::Death ? 1 : 0);
			AbilitySystemComponent->SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dead,
				NewDeathState == ERobotDeathState::Death ? 1 : 0);
		}
		return;
	}
	ObservedDeathState = NewDeathState;
	AActor* Owner = GetOwner();
	if (NewDeathState == ERobotDeathState::Alive || NewDeathState == ERobotDeathState::Immortal)
	{
		ClearGameplayTags();
		return;
	}
	if (OldDeathState == ERobotDeathState::Alive || OldDeathState == ERobotDeathState::Immortal)
	{
		if (AbilitySystemComponent)
		{
			AbilitySystemComponent->SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dying, 1);
		}
		OnDeathStarted.Broadcast(Owner);
	}
	if (NewDeathState == ERobotDeathState::Death)
	{
		if (AbilitySystemComponent)
		{
			AbilitySystemComponent->SetLooseGameplayTagCount(RobotGameplayTags::Status_Death_Dead, 1);
		}
		OnDeathFinished.Broadcast(Owner);
	}
}

void URobotHealthComponent::DamageSelfDestruct(bool bFellOutOfWorld)
{
	AActor* Owner = GetOwner();
	if (!Owner || !Owner->HasAuthority() || !AbilitySystemComponent
		|| AbilitySystemComponent->DeathState == ERobotDeathState::Death
		|| AbilitySystemComponent->DeathState == ERobotDeathState::DBNO
		|| AbilitySystemComponent->DeathState == ERobotDeathState::Immortal)
	{
		return;
	}
	AbilitySystemComponent->Server_ApplyDamage(RobotDamageTags::DamageType_Structure, MAX_flt, Owner);
	UE_LOG(LogRobot, Log, TEXT("角色触发自毁死亡。Owner=%s FellOutOfWorld=%s"),
		*GetNameSafe(Owner), bFellOutOfWorld ? TEXT("true") : TEXT("false"));
}

void URobotHealthComponent::InitializeWithAbilitySystem(URobotAbilitySystemComponent* InASC)
{
	AActor* Owner = GetOwner();
	if (!IsValid(Owner))
	{
		UE_LOG(LogRobot, Warning, TEXT("RobotHealthComponent 初始化时 Owner 为空。"));
		AbilitySystemComponent = nullptr;
		return;
	}
	ClearGameplayTags();

	AbilitySystemComponent = InASC;
	if (!AbilitySystemComponent)
	{
		UE_LOG(LogRobot, Warning, TEXT("RobotHealthComponent 初始化失败：ASC 为空。Owner=%s"), *GetNameSafe(GetOwner()));
		return;
	}
	HandleDeathStateChanged(AbilitySystemComponent->DeathState);
}

void URobotHealthComponent::UninitializeFromAbilitySystem()
{
	ClearGameplayTags();
	AbilitySystemComponent = nullptr;
}

ERobotDeathState URobotHealthComponent::GetDeathState() const
{
	return AbilitySystemComponent ? AbilitySystemComponent->DeathState : ObservedDeathState;
}
