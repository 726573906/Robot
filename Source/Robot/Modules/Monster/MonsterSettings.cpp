#include "MonsterSettings.h"

#include "MonsterCharacter.h"
#include "MonsterTags.h"
#include "Robot/Core/Character/Attribute/AttributeContainer.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeTags.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"

UMonsterSettings::UMonsterSettings()
{
	FMonsterDefinition DefaultMonster;
	DefaultMonster.MonsterId = TEXT("DefaultMonster");
	DefaultMonster.MonsterClass = AMonsterCharacter::StaticClass();
	DefaultMonster.Attributes.Add(RobotAttributeTags::XAttrKey_Base_Core, 100.0f);
	DefaultMonster.Attributes.Add(RobotAttributeTags::XAttrKey_Base_Structure, 100.0f);
	DefaultMonster.Attributes.Add(RobotAttributeTags::XAttrKey_Base_Armor, 25.0f);
	DefaultMonster.Attributes.Add(RobotAttributeTags::XAttrKey_Base_Insulation, 25.0f);
	DefaultMonster.Attributes.Add(RobotAttributeTags::XAttrKey_Base_EnergyCapacity, 100.0f);
	DefaultMonster.Attributes.Add(RobotAttributeTags::XAttrKey_Base_MoveSpeed, 300.0f);
	DefaultMonster.Attributes.Add(RobotAttributeTags::XAttrKey_Base_PowerOutput, 10.0f);
	DefaultMonster.Combat.DamageType = RobotDamageTags::DamageType_Structure;
	DefaultMonster.Combat.AttackEventTag = MonsterTags::Event_Attack;
	DefaultMonster.AI.MovementProfiles =
	{
		{MonsterTags::Movement_Idle, 0.0f},
		{MonsterTags::Movement_Patrol, 220.0f},
		{MonsterTags::Movement_Chase, 420.0f},
		{MonsterTags::Movement_Return, 480.0f}
	};
	MonsterDefinitions.Add(MoveTemp(DefaultMonster));
}

const FMonsterDefinition* UMonsterSettings::FindMonsterDefinition(const FName MonsterId) const
{
	if (MonsterId.IsNone()) return nullptr;
	const FMonsterDefinition* Result = nullptr;
	for (const FMonsterDefinition& Definition : MonsterDefinitions)
	{
		if (Definition.MonsterId != MonsterId) continue;
		if (Result) return nullptr;
		Result = &Definition;
	}
	return Result;
}

bool UMonsterSettings::ValidateMonsterDefinition(const FMonsterDefinition& Definition, FString& OutError)
{
	if (Definition.MonsterId.IsNone())
	{
		OutError = TEXT("MonsterId is required.");
		return false;
	}
	if (Definition.MonsterClass.IsNull())
	{
		OutError = FString::Printf(TEXT("Monster %s has no MonsterClass."), *Definition.MonsterId.ToString());
		return false;
	}
	const UClass* MonsterClass = Definition.MonsterClass.LoadSynchronous();
	if (!MonsterClass || !MonsterClass->IsChildOf(AMonsterCharacter::StaticClass()))
	{
		OutError = FString::Printf(TEXT("Monster %s MonsterClass must derive from AMonsterCharacter."),
			*Definition.MonsterId.ToString());
		return false;
	}
	const FGameplayTag VitalAttributes[] =
	{
		RobotAttributeTags::XAttrKey_Base_Core,
		RobotAttributeTags::XAttrKey_Base_Structure,
		RobotAttributeTags::XAttrKey_Base_EnergyCapacity
	};
	for (const FGameplayTag& Attribute : VitalAttributes)
	{
		const float* Value = Definition.Attributes.Find(Attribute);
		if (!Value || !FMath::IsFinite(*Value) || *Value <= 0.0f)
		{
			OutError = FString::Printf(TEXT("Monster %s requires a positive %s attribute."),
				*Definition.MonsterId.ToString(), *Attribute.ToString());
			return false;
		}
	}
	for (const TPair<FGameplayTag, float>& Pair : Definition.Attributes)
	{
		if (!Pair.Key.IsValid() || UAttributeContainer::IsDerivedAttribute(Pair.Key)
			|| !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			OutError = FString::Printf(TEXT("Monster %s contains an invalid attribute."), *Definition.MonsterId.ToString());
			return false;
		}
	}
	if (!RobotDamageTags::IsRobotAttributeDamageType(Definition.Combat.DamageType)
		|| !FMath::IsFinite(Definition.Combat.BaseDamage)
		|| Definition.Combat.BaseDamage < 0.0f || !FMath::IsFinite(Definition.Combat.AttackCooldown)
		|| Definition.Combat.AttackCooldown < 0.0f || !FMath::IsFinite(Definition.Combat.AttackWindup)
		|| Definition.Combat.AttackWindup < 0.0f || !FMath::IsFinite(Definition.Combat.AttackRecovery)
		|| Definition.Combat.AttackRecovery < 0.0f || !FMath::IsFinite(Definition.CorpseLifeSeconds)
		|| Definition.CorpseLifeSeconds < 0.0f)
	{
		OutError = FString::Printf(TEXT("Monster %s contains invalid combat timing or damage."), *Definition.MonsterId.ToString());
		return false;
	}
	const FMonsterAIConfig& AI = Definition.AI;
	if (!FMath::IsFinite(AI.SightRadius) || AI.SightRadius < 0.0f
		|| !FMath::IsFinite(AI.LoseSightRadius) || AI.LoseSightRadius < AI.SightRadius
		|| !FMath::IsFinite(AI.PeripheralVisionHalfAngle) || AI.PeripheralVisionHalfAngle < 0.0f
		|| AI.PeripheralVisionHalfAngle > 180.0f
		|| !FMath::IsFinite(AI.HearingRange) || AI.HearingRange < 0.0f
		|| !FMath::IsFinite(AI.AttackRange) || AI.AttackRange <= 0.0f
		|| !FMath::IsFinite(AI.LeashRadius) || AI.LeashRadius <= AI.AttackRange
		|| !FMath::IsFinite(AI.PatrolAcceptanceRadius) || AI.PatrolAcceptanceRadius <= 0.0f
		|| !FMath::IsFinite(AI.CombatAcceptanceRadius) || AI.CombatAcceptanceRadius <= 0.0f
		|| !FMath::IsFinite(AI.PatrolWaitSeconds) || AI.PatrolWaitSeconds < 0.0f
		|| !FMath::IsFinite(AI.InvestigateTimeout) || AI.InvestigateTimeout < 0.0f
		|| !FMath::IsFinite(AI.SearchTimeout) || AI.SearchTimeout < 0.0f
		|| AI.SearchPointCount < 0 || !FMath::IsFinite(AI.SearchRadius) || AI.SearchRadius <= 0.0f
		|| !FMath::IsFinite(AI.FlankChance) || AI.FlankChance < 0.0f || AI.FlankChance > 1.0f
		|| !FMath::IsFinite(AI.FlankRadius) || AI.FlankRadius <= 0.0f
		|| AI.TeamId < 0 || AI.TeamId > 254
		|| !FMath::IsFinite(AI.MoveFailureTimeout) || AI.MoveFailureTimeout <= 0.0f
		|| AI.MaxMoveRetries < 0
		|| !FMath::IsFinite(AI.DecisionInterval) || AI.DecisionInterval <= 0.0f)
	{
		OutError = FString::Printf(TEXT("Monster %s contains invalid AI distances or timing."), *Definition.MonsterId.ToString());
		return false;
	}
	TSet<int32> HostileTeamIds;
	for (const int32 HostileTeamId : AI.HostileTeamIds)
	{
		if (HostileTeamId < 0 || HostileTeamId > 254 || HostileTeamId == AI.TeamId
			|| HostileTeamIds.Contains(HostileTeamId))
		{
			OutError = FString::Printf(TEXT("Monster %s contains an invalid hostile team id."),
				*Definition.MonsterId.ToString());
			return false;
		}
		HostileTeamIds.Add(HostileTeamId);
	}
	if (!FMath::IsFinite(Definition.Presentation.MeshScale)
		|| Definition.Presentation.MeshScale <= 0.0f)
	{
		OutError = FString::Printf(TEXT("Monster %s contains an invalid presentation scale."),
			*Definition.MonsterId.ToString());
		return false;
	}
	if ((!Definition.Reward.ItemId.IsEmpty() && Definition.Reward.ItemCount <= 0)
		|| (Definition.Reward.ItemId.IsEmpty() && Definition.Reward.ItemCount != 0)
		|| Definition.Reward.ItemCount < 0 || Definition.Reward.Experience < 0)
	{
		OutError = FString::Printf(TEXT("Monster %s contains an invalid reward configuration."),
			*Definition.MonsterId.ToString());
		return false;
	}
	TSet<FGameplayTag> MovementTags;
	for (const FMonsterMovementProfile& Profile : AI.MovementProfiles)
	{
		if (!Profile.ProfileTag.IsValid() || MovementTags.Contains(Profile.ProfileTag)
			|| !FMath::IsFinite(Profile.MaxWalkSpeed) || Profile.MaxWalkSpeed < 0.0f)
		{
			OutError = FString::Printf(TEXT("Monster %s contains an invalid or duplicate movement profile."),
				*Definition.MonsterId.ToString());
			return false;
		}
		MovementTags.Add(Profile.ProfileTag);
	}
	const FGameplayTag RequiredMovementProfiles[] =
	{
		MonsterTags::Movement_Idle,
		MonsterTags::Movement_Patrol,
		MonsterTags::Movement_Chase,
		MonsterTags::Movement_Return
	};
	for (const FGameplayTag& RequiredProfile : RequiredMovementProfiles)
	{
		if (!MovementTags.Contains(RequiredProfile))
		{
			OutError = FString::Printf(TEXT("Monster %s is missing movement profile %s."),
				*Definition.MonsterId.ToString(), *RequiredProfile.ToString());
			return false;
		}
	}
	return true;
}

bool UMonsterSettings::ValidateSpawnDefinition(const FMonsterSpawnDefinition& Definition, FString& OutError)
{
	if (Definition.SpawnId.IsNone() || Definition.MonsterId.IsNone())
	{
		OutError = TEXT("Every enabled monster spawn requires SpawnId and MonsterId.");
		return false;
	}
	if (!Definition.SpawnTransform.IsValid()
		|| !FMath::IsFinite(Definition.InitialSpawnDelay) || Definition.InitialSpawnDelay < 0.0f
		|| !FMath::IsFinite(Definition.DefaultRespawnDelay) || Definition.DefaultRespawnDelay < 0.0f
		|| !FMath::IsFinite(Definition.RespawnDelayOverride) || Definition.RespawnDelayOverride < -1.0f)
	{
		OutError = FString::Printf(TEXT("Monster spawn %s contains an invalid transform or timing."),
			*Definition.SpawnId.ToString());
		return false;
	}
	for (const FVector& Point : Definition.PatrolPoints)
	{
		if (Point.ContainsNaN())
		{
			OutError = FString::Printf(TEXT("Monster spawn %s contains an invalid patrol point."),
				*Definition.SpawnId.ToString());
			return false;
		}
	}
	return true;
}

bool UMonsterSettings::Validate(FString& OutError) const
{
	OutError.Reset();
	if (!FMath::IsFinite(WorldSaveIntervalSeconds) || WorldSaveIntervalSeconds < 0.0f)
	{
		OutError = TEXT("WorldSaveIntervalSeconds must be finite and non-negative.");
		return false;
	}
	TSet<FName> MonsterIds;
	for (const FMonsterDefinition& Definition : MonsterDefinitions)
	{
		if (MonsterIds.Contains(Definition.MonsterId) || !ValidateMonsterDefinition(Definition, OutError))
		{
			if (OutError.IsEmpty()) OutError = FString::Printf(TEXT("Duplicate MonsterId: %s"), *Definition.MonsterId.ToString());
			return false;
		}
		MonsterIds.Add(Definition.MonsterId);
	}
	TSet<FName> SpawnIds;
	for (const FMonsterSpawnDefinition& Spawn : SpawnDefinitions)
	{
		if (!Spawn.bEnabled) continue;
		if (SpawnIds.Contains(Spawn.SpawnId) || !ValidateSpawnDefinition(Spawn, OutError)
			|| !MonsterIds.Contains(Spawn.MonsterId))
		{
			if (OutError.IsEmpty())
			{
				OutError = !MonsterIds.Contains(Spawn.MonsterId)
					? FString::Printf(TEXT("Spawn %s references unknown MonsterId %s."), *Spawn.SpawnId.ToString(), *Spawn.MonsterId.ToString())
					: FString::Printf(TEXT("Duplicate SpawnId: %s"), *Spawn.SpawnId.ToString());
			}
			return false;
		}
		SpawnIds.Add(Spawn.SpawnId);
	}
	return true;
}
