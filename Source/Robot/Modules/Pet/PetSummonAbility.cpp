#include "PetSummonAbility.h"

#include "PetSubsystem.h"
#include "PetTags.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Player/RobotPlayerState.h"

FGameplayTag URobotPetSummonAbility::GetTag() const
{
	return RobotPetTags::Skill_Pet_Summon;
}

void URobotPetSummonAbility::ActivateAbility(const FGameplayAbilitySpecHandle Handle,
	const FGameplayAbilityActorInfo* ActorInfo, const FGameplayAbilityActivationInfo ActivationInfo,
	const FGameplayEventData* TriggerEventData)
{
	URobotAbilitySystemComponent* ASC = ActorInfo
		? Cast<URobotAbilitySystemComponent>(ActorInfo->AbilitySystemComponent.Get()) : nullptr;
	ARobotPlayerState* PlayerState = ActorInfo
		? Cast<ARobotPlayerState>(ActorInfo->OwnerActor.Get()) : nullptr;
	FReplicatedMechanicalCoreState CoreState;
	UPetSubsystem* PetSubsystem = PlayerState && PlayerState->GetGameInstance()
		? PlayerState->GetGameInstance()->GetSubsystem<UPetSubsystem>() : nullptr;
	if (!ASC || !PlayerState || !PlayerState->HasAuthority() || !PetSubsystem
		|| !ASC->GetSelectedMechanicalCoreState(CoreState)
		|| !PetSubsystem->CanSummonPet(PlayerState->GetUniqueId(), CoreState.SlotIndex))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, true);
		return;
	}
	if (!CommitAbility(Handle, ActorInfo, ActivationInfo))
	{
		EndAbility(Handle, ActorInfo, ActivationInfo, true, false);
		return;
	}
	const bool bSummoned = PetSubsystem->Server_SummonPet(
		PlayerState->GetUniqueId(), CoreState.SlotIndex);
	EndAbility(Handle, ActorInfo, ActivationInfo, true, !bSummoned);
}
