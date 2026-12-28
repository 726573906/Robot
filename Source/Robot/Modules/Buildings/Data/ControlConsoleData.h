#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "ControlConsoleData.generated.h"

/** 操控台专用子建筑类型；None 保持原有独立建筑行为。 */
UENUM(BlueprintType)
enum class EControlConsoleBuildingType : uint8
{
	None,
	Console,
	Energy,
	Mining,
	Storage
};

/** 操控台及其子建筑的持久化运行数据。所有生产和能源状态都以此为权威快照。 */
USTRUCT(BlueprintType)
struct FControlConsoleBuildingData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	EControlConsoleBuildingType Type = EControlConsoleBuildingType::None;
	UPROPERTY(BlueprintReadOnly)
	bool bWorkEnabled = false;
	UPROPERTY(BlueprintReadOnly)
	float Energy = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	float EnergyCapacity = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	FString EnergyItemId;
	UPROPERTY(BlueprintReadOnly)
	float EnergyPerItem = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	FString ProductionItemId;
	UPROPERTY(BlueprintReadOnly)
	int64 ProductionCountPerCycle = 0;
	UPROPERTY(BlueprintReadOnly)
	float ProductionIntervalSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	float EnergyCostPerCycle = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	float ProductionElapsedSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	int32 StorageSlotCount = 0;
	UPROPERTY(BlueprintReadOnly)
	TArray<FItemData> StoredItems;

	bool IsValidForSave() const
	{
		return Energy >= 0.0f && EnergyCapacity >= 0.0f && Energy <= EnergyCapacity + KINDA_SMALL_NUMBER
			&& ProductionCountPerCycle >= 0 && ProductionIntervalSeconds >= 0.0f
			&& EnergyCostPerCycle >= 0.0f && ProductionElapsedSeconds >= 0.0f
			&& StorageSlotCount >= 0 && StoredItems.Num() <= StorageSlotCount;
	}
};
