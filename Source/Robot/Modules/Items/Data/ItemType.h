
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ItemType.generated.h"

/**
 * 
 */
UCLASS(Blueprintable)
class ROBOT_API UItemType : public UObject
{
	GENERATED_BODY()

public:
	static constexpr int32 Money = 100;
	/** 返回货币道具类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetMoney()
	{
		return Money;
	}

	static constexpr int32 Energy = 200;
	/** 返回能源道具类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetEnergy()
	{
		return Energy;
	}

	static constexpr int32 Harvest = 300;
	/** 返回采集物道具类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetHarvest()
	{
		return Harvest;
	}

	static constexpr int32 Ore = 600;
	/** 返回矿物道具类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetOre()
	{
		return Ore;
	}

	static constexpr int32 OreMaterial = 700;
	/** 返回矿物材料类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetOreMaterial()
	{
		return OreMaterial;
	}

	static constexpr int32 TalentMaterial = 800;

	/** 返回天赋材料类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetTalentMaterial()
	{
		return TalentMaterial;
	}

	static constexpr int32 ChestKey = 900;
	/** 返回宝箱钥匙类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetChestKey()
	{
		return ChestKey;
	}

	static constexpr int32 Core = 1000;
	/** 返回核心物品类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetCore()
	{
		return Core;
	}

	static constexpr int32 CoreMaterial = 1010;
	/** 返回核心材料类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetCoreMaterial()
	{
		return CoreMaterial;
	}

	static constexpr int32 CoreBlueprint = 1020;
	/** 返回核心图纸类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetCoreBlueprint()
	{
		return CoreBlueprint;
	}

	static constexpr int32 Building = 2000;
	/** 返回建筑物品类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetBuilding()
	{
		return Building;
	}

	static constexpr int32 BuildingMaterial = 2010;
	/** 返回建筑材料类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetBuildingMaterial()
	{
		return BuildingMaterial;
	}

	static constexpr int32 BuildingRepair = 2020;
	/** 返回建筑维修道具类型编码；ItemConfig.Data1 为回复血量，Data2 为维修秒数。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetBuildingRepair()
	{
		return BuildingRepair;
	}

	static constexpr int32 TaskItem = 3000;
	/** 返回任务道具类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetTaskItem()
	{
		return TaskItem;
	}

	static constexpr int32 TaskItemMaterial = 3010;
	/** 返回图鉴材料类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetTaskItemMaterial()
	{
		return TaskItemMaterial;
	}

	static constexpr int32 ReviveItem = 4000;
	/** 返回复活道具类型编码。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetReviveItem()
	{
		return ReviveItem;
	}

	static constexpr int32 PlantAccelerator = 5000;
	/** 返回种植催熟道具类型编码；ItemConfig.Data1/Data2 分别为减时秒数和变异概率。 */
	UFUNCTION(BlueprintPure, Category="ItemType")
	static int32 GetPlantAccelerator()
	{
		return PlantAccelerator;
	}
};
