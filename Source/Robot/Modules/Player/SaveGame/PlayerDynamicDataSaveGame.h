
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Core/Character/RobotDeathState.h"
#include "Robot/Core/Character/Attribute/RobotAttributeSystemTypes.h"
#include "PlayerDynamicDataSaveGame.generated.h"

class ARobotPlayerState;

/** 玩家基础属性层、死亡状态、温度与持久 Buff 的独立运行时存档。 */
USTRUCT(BlueprintType)
struct FPlayerRuntimeSaveData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bHasTransform = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FTransform Transform = FTransform::Identity;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="XAttrKey"))
	TMap<FGameplayTag, float> XAttribute;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	ERobotDeathState SavedDeathState = ERobotDeathState::Alive;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bHasDeathState = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0.0"))
	float NearDeathRemainingSeconds = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bHasNearDeathTimer = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float CurrentTemperature = 20.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bHasTemperature = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FActiveRobotBuff> ActiveBuffs;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(Categories="Robot.DeathReason"))
	FGameplayTag SavedDeathReason;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bManualReviveTransactionPending = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString ManualReviveTransactionId;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FString> AppliedBuildingRepairTransactionIds;
	/** 已写入玩家运行态的恢复道具事务回执，用于和付款玩家背包日志对账。 */
	UPROPERTY()
	TArray<FString> AppliedRecoveryItemTransactionIds;
};

/** 保存玩家属性系统运行时快照的独立存档对象。 */
UCLASS()
class ROBOT_API UPlayerDynamicDataSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

	UPROPERTY()
	FPlayerRuntimeSaveData RuntimeData;

public:
	virtual bool ValidateSaveData() const override;

	const FPlayerRuntimeSaveData& GetRuntimeData() const { return RuntimeData; }
	void SetRuntimeData(const FPlayerRuntimeSaveData& NewRuntimeData) { RuntimeData = NewRuntimeData; }
};
