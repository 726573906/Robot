#include "CombatPetAIController.h"

#include "CombatPetActor.h"
#include "EngineUtils.h"
#include "Robot/Modules/Monster/MonsterAttributeComponent.h"
#include "Robot/Modules/Monster/MonsterCharacter.h"

void ACombatPetAIController::UpdateFollow()
{
	Super::UpdateFollow();
	ACombatPetActor* Pet = Cast<ACombatPetActor>(GetPawn());
	if (!IsValid(Pet) || !Pet->HasAuthority())
	{
		return;
	}
	AMonsterCharacter* NearestTarget = nullptr;
	float NearestDistanceSquared = FMath::Square(Pet->GetFixedSkillRange());
	for (TActorIterator<AMonsterCharacter> It(GetWorld()); It; ++It)
	{
		AMonsterCharacter* Candidate = *It;
		if (!IsValid(Candidate) || !Candidate->GetMonsterAttributes()
			|| Candidate->GetMonsterAttributes()->IsDead() || !LineOfSightTo(Candidate))
		{
			continue;
		}
		const float DistanceSquared = FVector::DistSquared(Pet->GetActorLocation(), Candidate->GetActorLocation());
		if (DistanceSquared <= NearestDistanceSquared)
		{
			NearestDistanceSquared = DistanceSquared;
			NearestTarget = Candidate;
		}
	}
	if (NearestTarget)
	{
		Pet->Server_TryUseFixedSkill(NearestTarget);
	}
}
