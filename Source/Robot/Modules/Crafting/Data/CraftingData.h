#pragma once

#include "CoreMinimal.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameplayTagContainer.h"
#include "Robot/Modules/Items/Data/ItemDatas.h"
#include "CraftingData.generated.h"

/** 维修任务在完成时需要从建筑容器中扣除的一项材料。 */
USTRUCT(BlueprintType)
struct FCraftingProcessMaterial
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FString ItemId;
	UPROPERTY(BlueprintReadOnly)
	int64 Count = 0;
	UPROPERTY(BlueprintReadOnly)
	int32 Value = 0;

	bool IsValid() const { return !ItemId.IsEmpty() && Count > 0; }
};

USTRUCT(BlueprintType)
struct FCraftingProcessData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FString RecipeId;

	UPROPERTY(BlueprintReadOnly)
	int64 StartUnixSeconds = 0;

	UPROPERTY(BlueprintReadOnly)
	int64 FinishUnixSeconds = 0;

	UPROPERTY(BlueprintReadOnly, meta=(Categories="Robot.Repair.Type"))
	FGameplayTag ProcessType;
	UPROPERTY(BlueprintReadOnly)
	FUniqueNetIdRepl InitiatorUserId;
	UPROPERTY(BlueprintReadOnly)
	int32 TargetSlot = INDEX_NONE;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="XAttrKey"))
	FGameplayTag TargetAttribute;
	UPROPERTY(BlueprintReadOnly)
	float RestoreAmount = 0.0f;
	UPROPERTY(BlueprintReadOnly)
	TArray<FCraftingProcessMaterial> Materials;
	/** 仅服务器维修事务和世界存档使用；包含属性 Map，不进入普通结构体网络复制。 */
	UPROPERTY(BlueprintReadOnly, NotReplicated)
	FItemData ResultItem;
	/** 启动维修时锁定的原核心快照；包含属性 Map，不进入普通结构体网络复制。 */
	UPROPERTY(BlueprintReadOnly, NotReplicated)
	FItemData SourceItem;
	UPROPERTY(BlueprintReadOnly)
	FString TransactionId;

	bool IsActive() const
	{
		return (!RecipeId.IsEmpty() || ProcessType.IsValid())
			&& StartUnixSeconds > 0 && FinishUnixSeconds >= StartUnixSeconds;
	}

	bool IsEmpty() const
	{
		return RecipeId.IsEmpty() && !ProcessType.IsValid() && StartUnixSeconds == 0
			&& FinishUnixSeconds == 0 && !InitiatorUserId.IsValid() && TargetSlot == INDEX_NONE
			&& !TargetAttribute.IsValid() && FMath::IsNearlyZero(RestoreAmount)
			&& Materials.IsEmpty() && ResultItem.ItemId.IsEmpty() && SourceItem.ItemId.IsEmpty()
			&& TransactionId.IsEmpty();
	}
};

/**
 * 客户端界面需要的轻量任务状态。
 * 核心维修的完整道具属性快照只留在服务器世界存档，避免把含 TMap 的 FItemData 放进普通复制结构体。
 */
USTRUCT(BlueprintType)
struct FReplicatedCraftingProcessData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FString RecipeId;
	UPROPERTY(BlueprintReadOnly)
	int64 StartUnixSeconds = 0;
	UPROPERTY(BlueprintReadOnly)
	int64 FinishUnixSeconds = 0;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="Robot.Repair.Type"))
	FGameplayTag ProcessType;
	UPROPERTY(BlueprintReadOnly)
	int32 TargetSlot = INDEX_NONE;
	UPROPERTY(BlueprintReadOnly, meta=(Categories="XAttrKey"))
	FGameplayTag TargetAttribute;
	UPROPERTY(BlueprintReadOnly)
	float RestoreAmount = 0.0f;

	bool IsActive() const
	{
		return (!RecipeId.IsEmpty() || ProcessType.IsValid())
			&& StartUnixSeconds > 0 && FinishUnixSeconds >= StartUnixSeconds;
	}

	void SetFromServerProcess(const FCraftingProcessData& Process)
	{
		RecipeId = Process.RecipeId;
		StartUnixSeconds = Process.StartUnixSeconds;
		FinishUnixSeconds = Process.FinishUnixSeconds;
		ProcessType = Process.ProcessType;
		TargetSlot = Process.TargetSlot;
		TargetAttribute = Process.TargetAttribute;
		RestoreAmount = Process.RestoreAmount;
	}
};

/** 一个建筑合成组件的世界共享数据。 */
USTRUCT(BlueprintType)
struct FCraftingBuildingData : public FItemDatas
{
	GENERATED_BODY()

	UPROPERTY()
	FString BuildingUniqueId;

	UPROPERTY()
	FName CraftingGroup;

	UPROPERTY()
	int32 InventorySize = 30;

	UPROPERTY()
	FCraftingProcessData Process;
};
