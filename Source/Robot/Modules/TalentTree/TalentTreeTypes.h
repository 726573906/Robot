
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "TalentTreeTypes.generated.h"

/** 天赋权限属性池中的唯一条目；只保存节点类型和当前等级。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRobotTalentPermissionAttribute
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FGameplayTag Node;

	UPROPERTY(BlueprintReadOnly, meta=(ClampMin="0"))
	int32 Level = 0;
};

/** 玩家已解锁的天赋权限池；不保存配置文本或 UI 数据。 */
USTRUCT(BlueprintType)
struct ROBOT_API FRobotTalentPermissionPool
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	TArray<FRobotTalentPermissionAttribute> Attributes;

	int32 FindLevel(const FGameplayTag& Node) const
	{
		if (!Node.IsValid())
		{
			return INDEX_NONE;
		}
		if (const FRobotTalentPermissionAttribute* Found = Attributes.FindByPredicate(
			[&Node](const FRobotTalentPermissionAttribute& Entry)
			{
				return Entry.Node == Node;
			}))
		{
			return Found->Level;
		}
		return INDEX_NONE;
	}

	bool Contains(const FGameplayTag& Node) const
	{
		return FindLevel(Node) != INDEX_NONE;
	}

	void SetLevel(const FGameplayTag& Node, const int32 Level)
	{
		if (!Node.IsValid() || Level < 0)
		{
			return;
		}
		if (FRobotTalentPermissionAttribute* Existing = Attributes.FindByPredicate(
			[&Node](FRobotTalentPermissionAttribute& Entry)
			{
				return Entry.Node == Node;
			}))
		{
			Existing->Level = Level;
			return;
		}
		FRobotTalentPermissionAttribute& NewEntry = Attributes.AddDefaulted_GetRef();
		NewEntry.Node = Node;
		NewEntry.Level = Level;
	}
};

USTRUCT(BlueprintType)
struct ROBOT_API FRobotTalentFunctionValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FGameplayTag FunctionType;
	UPROPERTY(BlueprintReadOnly)
	float Value = 0.0f;
};

/** 天赋升级请求的客户端/服务器处理结果；属于固定流程状态而非可扩展数据分类。 */
UENUM(BlueprintType)
enum class ETalentTreeRequestResult : uint8
{
	Accepted,
	Completed,
	ClientRejected,
	ServerRejected,
	NotReady,
	InvalidConfig,
	NodeLocked,
	LevelMax,
	NeedItemMissing,
	AlreadyProcessing,
	SaveFailed
};

/** 天赋升级跨存档事务阶段；属于固定事务流程状态。 */
UENUM()
enum class ETalentTreeTransactionPhase : uint8
{
	Prepared,
	InventoryCommitted
};

