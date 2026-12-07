#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MonsterTypes.generated.h"

class AMonsterCharacter;
class UAnimInstance;
class UAnimMontage;
class USkeletalMesh;
class UStateTree;

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterRewardConfig
{
	GENERATED_BODY()

	/** Optional external reward/loot table key reserved for a future reward service; it is not auto-granted by the Monster module. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName RewardId = NAME_None;

	/** Optional item payload written to the monster corpse chest; it is claimed through the shared chest flow. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString ItemId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0"))
	int64 ItemCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 Experience = 0;
};

UENUM(BlueprintType)
enum class EMonsterAIState : uint8
{
	Idle,
	Patrol,
	Investigate,
	Chase,
	Attack,
	Search,
	LeashReturn,
	FlankStrafe,
	Dead
};

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterMovementProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="Monster.Movement"))
	FGameplayTag ProfileTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float MaxWalkSpeed = 300.0f;
};

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterAIConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float SightRadius = 1800.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float LoseSightRadius = 2200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0", ClampMax="180.0"))
	float PeripheralVisionHalfAngle = 70.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float HearingRange = 1400.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float AttackRange = 180.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float LeashRadius = 3000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float PatrolAcceptanceRadius = 80.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float CombatAcceptanceRadius = 75.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float PatrolWaitSeconds = 2.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float InvestigateTimeout = 8.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float SearchTimeout = 12.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 SearchPointCount = 3;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float SearchRadius = 600.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bEnableFlankStrafe = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0", ClampMax="1.0"))
	float FlankChance = 0.15f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float FlankRadius = 450.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.05"))
	float DecisionInterval = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bCanTargetOtherMonsters = false;

	/** Generic AI team identifier. FGenericTeamId::NoTeam (255) is used when set outside 0-254. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0", ClampMax="254"))
	int32 TeamId = 10;

	/** Teams this monster treats as hostile. An empty list keeps same-team friendly and other known teams neutral. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<int32> HostileTeamIds;

	/** Whether untagged pawn targets, such as player characters without a team interface, are valid targets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bTargetNeutralPawns = true;

	/** Whether non-pawn actors without a team interface may be targeted. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bTargetNeutralActors = false;


	/** Maximum time without meaningful movement before a navigation request is retried. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.1"))
	float MoveFailureTimeout = 3.0f;

	/** Number of retries after a navigation request times out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 MaxMoveRetries = 2;

	/** Prevents a monster from remaining permanently outside its leash when the return path is invalid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bTeleportToAnchorAfterLeashFailure = true;


	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(TitleProperty="ProfileTag"))
	TArray<FMonsterMovementProfile> MovementProfiles;
};

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterPresentationConfig
{
	GENERATED_BODY()

	/** Optional mesh applied by the C++ spawn path. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSoftObjectPtr<USkeletalMesh> Mesh;

	/** Optional animation class applied by the C++ spawn path. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSoftClassPtr<UAnimInstance> AnimClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.01"))
	float MeshScale = 1.0f;
};

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterCombatConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="DamageType"))
	FGameplayTag DamageType;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float BaseDamage = 10.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float AttackCooldown = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float AttackWindup = 0.25f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float AttackRecovery = 0.45f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSoftObjectPtr<UAnimMontage> AttackMontage;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSoftObjectPtr<UAnimMontage> DeathMontage;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="Monster.Attack"))
	FGameplayTag AttackEventTag;
};

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName MonsterId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSoftClassPtr<AMonsterCharacter> MonsterClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TSoftObjectPtr<UStateTree> StateTree;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="XAttrKey", ClampMin="0.0"))
	TMap<FGameplayTag, float> Attributes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FMonsterAIConfig AI;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FMonsterCombatConfig Combat;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FMonsterRewardConfig Reward;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FMonsterPresentationConfig Presentation;

	/** 兼容旧配置保留；尸体现在由刷新点复活流程统一销毁，不再按该时间提前消失。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float CorpseLifeSeconds = 5.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bPersistCurrentAttributes = true;
};

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterSpawnDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName SpawnId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName MonsterId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FTransform SpawnTransform = FTransform::Identity;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float InitialSpawnDelay = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="-1.0"))
	float RespawnDelayOverride = -1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float DefaultRespawnDelay = 30.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bEnabled = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bPersistState = true;

	/** World-space patrol positions for settings-based spawns. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FVector> PatrolPoints;
};

USTRUCT(BlueprintType)
struct ROBOT_API FMonsterRuntimeSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FName SpawnId = NAME_None;

	UPROPERTY(BlueprintReadOnly)
	FName MonsterId = NAME_None;

	UPROPERTY(BlueprintReadOnly)
	EMonsterAIState AIState = EMonsterAIState::Idle;

	UPROPERTY(BlueprintReadOnly)
	bool bAlive = false;

	UPROPERTY(BlueprintReadOnly)
	FTransform Transform = FTransform::Identity;

	UPROPERTY(BlueprintReadOnly)
	int64 NextRespawnUnixSeconds = 0;
};

