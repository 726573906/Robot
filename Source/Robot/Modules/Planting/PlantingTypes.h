#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "PlantingTypes.generated.h"

USTRUCT(BlueprintType)
struct ROBOT_API FPlantingConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString SeedItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1")) int64 GrowthSeconds = 60;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString MatureItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString MutatedItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1")) int64 HarvestCount = 1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FName MutationSeason;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0", ClampMax="100")) float MutationChancePercent = 0.0f;
	bool IsValid() const { return !Id.IsEmpty() && !SeedItemId.IsEmpty() && GrowthSeconds > 0 && !MatureItemId.IsEmpty() && HarvestCount > 0 && MutationChancePercent >= 0.0f && MutationChancePercent <= 100.0f; }
};

USTRUCT(BlueprintType)
struct ROBOT_API FSeedHybridConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString Key;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString SeedItemId1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString SeedItemId2;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0", ClampMax="100")) float SuccessChancePercent = 0.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) FString ResultItemId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1")) int64 HybridSeconds = 60;
	bool IsValid() const { return !Key.IsEmpty() && !SeedItemId1.IsEmpty() && !SeedItemId2.IsEmpty() && SeedItemId1 != SeedItemId2 && !ResultItemId.IsEmpty() && HybridSeconds > 0 && SuccessChancePercent >= 0.0f && SuccessChancePercent <= 100.0f; }
};

USTRUCT(BlueprintType)
struct ROBOT_API FPlantingBuildingState
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FString BuildingUniqueId;
	UPROPERTY(BlueprintReadOnly) FString PlantingId;
	UPROPERTY(BlueprintReadOnly) FItemData Seed;
	UPROPERTY(BlueprintReadOnly) bool bGrowing = false;
	UPROPERTY(BlueprintReadOnly) int64 StartUnixSeconds = 0;
	UPROPERTY(BlueprintReadOnly) int64 ReadyUnixSeconds = 0;
	UPROPERTY(BlueprintReadOnly) float AcceleratorMutationChance = 0.0f;
};

USTRUCT(BlueprintType)
struct ROBOT_API FSeedHybridBuildingState
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FString BuildingUniqueId;
	UPROPERTY(BlueprintReadOnly) FItemData SeedA;
	UPROPERTY(BlueprintReadOnly) FItemData SeedB;
	UPROPERTY(BlueprintReadOnly) bool bRunning = false;
	UPROPERTY(BlueprintReadOnly) bool bFinished = false;
	UPROPERTY(BlueprintReadOnly) bool bSuccess = false;
	UPROPERTY(BlueprintReadOnly) FString ResultItemId;
	UPROPERTY(BlueprintReadOnly) int64 ReadyUnixSeconds = 0;
};

UENUM()
enum class EPlantingTransactionTarget : uint8
{
	Planter,
	Hybridizer
};

UENUM()
enum class EPlantingTransactionPhase : uint8
{
	Prepared,
	InventoryCommitted
};

/** 跨世界存档与玩家背包存档的持久化事务日志。 */
USTRUCT()
struct ROBOT_API FPlantingTransactionJournal
{
	GENERATED_BODY()

	UPROPERTY() FString TransactionId;
	UPROPERTY() FString UserKey;
	UPROPERTY() FString BuildingUniqueId;
	UPROPERTY() EPlantingTransactionTarget Target = EPlantingTransactionTarget::Planter;
	UPROPERTY() bool bPreviousStateExists = false;
	UPROPERTY() bool bCommittedStateExists = false;
	UPROPERTY() FPlantingBuildingState PreviousPlanterState;
	UPROPERTY() FPlantingBuildingState CommittedPlanterState;
	UPROPERTY() FSeedHybridBuildingState PreviousHybridState;
	UPROPERTY() FSeedHybridBuildingState CommittedHybridState;
	UPROPERTY() int32 InventorySlot = INDEX_NONE;
	UPROPERTY() FItemData InventoryChange;
	UPROPERTY() EPlantingTransactionPhase Phase = EPlantingTransactionPhase::Prepared;
};

/** 网络状态不携带 FItemData.AttributeValues Map，避免 UE 复制系统拒绝 Map。 */
USTRUCT(BlueprintType)
struct ROBOT_API FPlantingReplicatedView
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FString PlantingId;
	UPROPERTY(BlueprintReadOnly) FString SeedItemId;
	UPROPERTY(BlueprintReadOnly) bool bGrowing = false;
	UPROPERTY(BlueprintReadOnly) int64 ReadyUnixSeconds = 0;
};

USTRUCT(BlueprintType)
struct ROBOT_API FHybridReplicatedView
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FString SeedItemIdA;
	UPROPERTY(BlueprintReadOnly) FString SeedItemIdB;
	UPROPERTY(BlueprintReadOnly) bool bRunning = false;
	UPROPERTY(BlueprintReadOnly) bool bFinished = false;
	UPROPERTY(BlueprintReadOnly) bool bSuccess = false;
	UPROPERTY(BlueprintReadOnly) FString ResultItemId;
	UPROPERTY(BlueprintReadOnly) int64 ReadyUnixSeconds = 0;
};

UENUM(BlueprintType)
enum class EPlantingOperationResult : uint8 { Accepted, Invalid, NotReady, Mature, InventoryRejected, AlreadyMature, NotFound };
