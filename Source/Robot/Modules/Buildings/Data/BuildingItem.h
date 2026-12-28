
#pragma once

#include "CoreMinimal.h"
#include "BuildingState.h"
#include "BuildingRepairData.h"
#include "Robot/Modules/Buildings/Cfgs/BuildingConfig.h"
#include "Robot/Modules/Buildings/UGCPartition/UGCPartitionSystem.h"
#include "Robot/Modules/Items/Cfgs/ItemConfig.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "UObject/Object.h"
#include "BuildingItem.generated.h"

/**
 * 
 */
UCLASS(Blueprintable)
class ROBOT_API UBuildingItem : public UObject
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FString UniqueId;
	UPROPERTY()
	FString ParentUniqueId;
	/** 新建筑保存服务器 PlayerAccountId；旧数据可能仍为平台身份键。 */
	UPROPERTY()
	FString OwnerUserId;
	UPROPERTY()
	FGuid Guid;
	UPROPERTY(Transient)
	FTransform Transform;
	UPROPERTY(Transient)
	FBuildingConfig BuildingConfig;
	UPROPERTY(Transient)
	FItemConfig ItemConfig;
	UPROPERTY(Transient)
	TArray<UBuildingItem*> Children;
	UPROPERTY(Transient)
	bool bChild = false;
	UPROPERTY(Transient)
	bool bRemoved = false;
	UPROPERTY(Transient)
	float MaxHealth = 1.0f;
	UPROPERTY(Transient)
	float CurrentHealth = 1.0f;
	UPROPERTY(Transient)
	FBuildingRepairData RepairData;
	UPROPERTY(Transient)
	FControlConsoleBuildingData ControlConsoleData;
	/** 建筑道具的实例值；放置、世界存档和拆除返还共用同一份权威数据。 */
	UPROPERTY(Transient)
	int32 ItemValue = 0;
	UPROPERTY()
	FString SystemBuildingKey;

public:
	UPROPERTY(Transient)
	bool bAttached = false;
	UPROPERTY(Transient)
	AActor* Parent = nullptr;
	UPROPERTY(Transient)
	AActor* Actor = nullptr;
	UPROPERTY()
	TArray<FGuid> ChildrenGuids;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FGuid ParentStreamingID;
	UPROPERTY(Transient)
	int64 StartTime = 0;
	UPROPERTY(Transient)
	int64 BuildTime = 0;
	UPROPERTY()
	EBuildingState State = EBuildingState::Building;
	/** 查询或计算 IsChild。 */
	UFUNCTION(BlueprintPure)
	bool IsChild() const
	{
		return bChild;
	};

	void SetData(FString InUniqueId, const FBuildingConfig& InBuildingConfig, const FItemConfig& InItemConfig,
		const FTransform& InTransform, const int64& Time, const int64 InBuildTime,
		FString InParentUniqueId, FString InOwnerUserId, const float InMaxHealth, const float InCurrentHealth,
		const int32 InItemValue = -1, const FBuildingRepairData& InRepairData = FBuildingRepairData())
	{
		UniqueId = InUniqueId;
		ParentUniqueId = InParentUniqueId;
		OwnerUserId = InOwnerUserId;
		Transform = InTransform;
		BuildingConfig = InBuildingConfig;
		ItemConfig = InItemConfig;
		StartTime = Time;
		BuildTime = FMath::Max<int64>(0, InBuildTime);
		MaxHealth = FMath::Max(1.0f, InMaxHealth);
		CurrentHealth = FMath::Clamp(InCurrentHealth, 0.0f, MaxHealth);
		RepairData = InRepairData;
		ItemValue = InItemValue >= 0 ? InItemValue : FMath::Max(0, ItemConfig.TotalValue);
		Guid = FGuid::NewGuid();
		bChild = !ParentUniqueId.IsEmpty();
	}

	FString GetOwnerUserId() const
	{
		return OwnerUserId;
	}

	FString GetOwnerPlayerAccountId() const
	{
		return RobotPlayerIdentity::IsValidServerPlayerId(OwnerUserId) ? OwnerUserId : FString();
	}

	void MarkRemoved()
	{
		bRemoved = true;
	}

	bool IsRemoved() const
	{
		return bRemoved;
	}

	void SetState(EBuildingState InState)
	{
		if (State != InState)
		{
			State = InState;
		}
	}

	EBuildingState GetState() const
	{
		return State;
	}

	int64 GetStartTime() const
	{
		return StartTime;
	}

	int64 GetBuildingTime() const
	{
		return BuildTime;
	}

	float GetMaxHealth() const
	{
		return MaxHealth;
	}

	float GetCurrentHealth() const
	{
		return CurrentHealth;
	}

	void SetCurrentHealth(const float InCurrentHealth)
	{
		CurrentHealth = FMath::Clamp(InCurrentHealth, 0.0f, MaxHealth);
	}

	const FBuildingRepairData& GetRepairData() const
	{
		return RepairData;
	}

	void SetRepairData(const FBuildingRepairData& InRepairData)
	{
		RepairData = InRepairData;
	}

	const FControlConsoleBuildingData& GetControlConsoleData() const
	{
		return ControlConsoleData;
	}

	void SetControlConsoleData(const FControlConsoleBuildingData& InData)
	{
		ControlConsoleData = InData;
	}

	int32 GetChildCount() const
	{
		return Children.Num();
	}

	void AddChild(UBuildingItem* Child)
	{
		if (Child)
		{
			Children.AddUnique(Child);
			ChildrenGuids.AddUnique(Child->GetGuid());
			Child->ParentStreamingID = Guid;
		}
	}

	void RemoveChild(UBuildingItem* Child)
	{
		if (Child)
		{
			Children.Remove(Child);
			ChildrenGuids.Remove(Child->GetGuid());
			Child->ParentStreamingID.Invalidate();
		}
	}

	bool HasChildren() const
	{
		return !Children.IsEmpty();
	}

	FGuid GetGuid() const
	{
		return Guid;
	}

	/** 查询或计算 GetUniqueId。 */
	UFUNCTION(BlueprintPure)
	FString GetUniqueId() const
	{
		return UniqueId;
	}

	/** 查询或计算 GetParentUniqueId。 */
	UFUNCTION(BlueprintPure)
	FString GetParentUniqueId() const
	{
		return ParentUniqueId;
	}


	UFUNCTION()
	FTransform GetTransform() const
	{
		return Transform;
	}

	UFUNCTION()
	FSoftClassPath GetActorPath() const
	{
		return ItemConfig.Actor;
	}

	UFUNCTION()
	FString GetItemId() const
	{
		return ItemConfig.Id;
	}

	UFUNCTION()
	int32 GetValue() const
	{
		return ItemValue;
	}
	void SetSystemBuildingKey(const FString& InKey) { SystemBuildingKey = InKey; }
	const FString& GetSystemBuildingKey() const { return SystemBuildingKey; }

	/** 服务器更新需要随拆除道具保留的实例值。 */
	void SetValue(const int32 InValue)
	{
		ItemValue = FMath::Clamp(InValue, 0, FMath::Max(0, ItemConfig.TotalValue));
	}

	UFUNCTION()
	TArray<UBuildingItem*> GetChildren() const
	{
		return Children;
	}

	FBuildingConfig GetBuildingConfig() const
	{
		return BuildingConfig;
	}

	FItemConfig GetItemConfig() const
	{
		return ItemConfig;
	}

	void CheckAttachStreaming()
	{
		if (Parent && Actor && !bAttached)
		{
			bAttached = true;
			Actor->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
		}
	};

	void BindChildrenAreaData()
	{
		for (UBuildingItem* Child : Children)
		{
			if (Child)
			{
				Child->ParentStreamingID = GetGuid();
				ChildrenGuids.AddUnique(Child->GetGuid());
			}
		}
	}

	void OnItemUnload()
	{
		Actor = nullptr;
		Parent = nullptr;
		bAttached = false;
	};

	FName GetGridName() const
	{
		double Size = BuildingConfig.OccupiedBounds.GetSize().Size();
		return UUGCPartitionSystem::Get(this->GetOuter()).GetGridNameBySize(Size);
	}
};
