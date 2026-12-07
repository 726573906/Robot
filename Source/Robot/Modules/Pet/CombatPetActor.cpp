#include "CombatPetActor.h"

#include "CombatPetAIController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Modules/Monster/MonsterAttributeComponent.h"
#include "Robot/Modules/Monster/MonsterCharacter.h"

ACombatPetActor::ACombatPetActor()
{
	AIControllerClass = ACombatPetAIController::StaticClass();
}

bool ACombatPetActor::Server_TryUseFixedSkill(AMonsterCharacter* Target)
{
	FGameplayTagContainer CoreDamageTypes;
	float CoreDamage = 0.0f;
	ARobotPlayerState* OwnerPlayerState = GetPetOwnerPlayerState();
	UMechanicalCoreSubsystem* CoreSubsystem = OwnerPlayerState && OwnerPlayerState->GetGameInstance()
		? OwnerPlayerState->GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
	if (!HasAuthority() || !GetWorld() || !IsValid(Target) || !Target->GetMonsterAttributes()
		|| Target->GetMonsterAttributes()->IsDead()
		|| !FMath::IsFinite(FixedSkillRange) || FixedSkillRange <= 0.0f
		|| FVector::DistSquared(GetActorLocation(), Target->GetActorLocation()) > FMath::Square(FixedSkillRange))
	{
		return false;
	}
	if (!CoreSubsystem || !OwnerPlayerState || !CoreSubsystem->GetPetCoreCombatProfile(
		OwnerPlayerState->GetUniqueId(), GetCoreSlotIndex(), CoreDamageTypes, CoreDamage))
	{
		return false;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now < NextFixedSkillWorldTime)
	{
		return false;
	}
	NextFixedSkillWorldTime = Now + FMath::Max(0.0f, FixedSkillCooldown);
	for (const FGameplayTag& DamageType : CoreDamageTypes)
	{
		Target->Server_ApplyMonsterDamage(DamageType, CoreDamage,
			OwnerPlayerState ? static_cast<AActor*>(OwnerPlayerState) : this);
	}
	Multicast_FixedSkillPresentation(Target);
	return true;
}

void ACombatPetActor::Multicast_FixedSkillPresentation_Implementation(AActor* Target)
{
	OnFixedSkillUsed.Broadcast(Target);
}
