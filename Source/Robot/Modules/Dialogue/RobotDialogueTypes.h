#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"
#include "RobotDialogueTypes.generated.h"

class ULevelSequence;
class UMediaSource;
class USoundBase;
class UTexture2D;
class UUserWidget;

/** 对话文本的说话方。 */
UENUM(BlueprintType)
enum class EDialogueNodeType : uint8
{
	NPC = 0 UMETA(DisplayName="NPC"),
	Player = 1 UMETA(DisplayName="Player")
};

/** 对话节点或选项触发的服务器权威背包动作。 */
UENUM(BlueprintType)
enum class EDialogueItemActionType : uint8
{
	GiveItem,
	TakeItem
};

/** 分组内存在多个可用对话时的选择策略。 */
UENUM(BlueprintType)
enum class EDialogueGroupSelectionMode : uint8
{
	HighestPriority,
	WeightedRandomAmongHighestPriority
};

/** 条件不满足时选项的客户端表现规则。 */
UENUM(BlueprintType)
enum class EDialogueOptionUnavailableBehavior : uint8
{
	Hide,
	Disable
};

/** 对话结束时由客户端表现执行器处理的事件类型。 */
UENUM(BlueprintType)
enum class EDialogueEndEventType : uint8
{
	PlaySound,
	PlayMusic,
	PlayLevelSequence,
	PlayVideo,
	OpenWidget,
	Custom
};

/** 对话请求的最终结果。 */
UENUM(BlueprintType)
enum class EDialogueRequestResult : uint8
{
	Succeeded,
	Completed,
	Cancelled,
	ClientRejected,
	NotReady,
	NotFound,
	ConditionsNotMet,
	InvalidState,
	InvalidOption,
	InventoryRejected,
	SaveFailed,
	Busy
};

USTRUCT(BlueprintType)
struct ROBOT_API FDialogueItemRequirement
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue")
	FString ItemId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue", meta=(ClampMin="1"))
	int64 Count = 1;
};

/** 对话和选项共用的组合条件；全部条件同时满足才算通过。 */
USTRUCT(BlueprintType)
struct ROBOT_API FDialogueConditionSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Condition")
	TArray<FDialogueItemRequirement> RequiredItems;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Condition")
	TArray<FName> RequiredCompletedDialogueIds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Condition")
	TArray<FName> RequiredTriggeredDialogueIds;
};

USTRUCT(BlueprintType)
struct ROBOT_API FDialogueItemAction
{
	GENERATED_BODY()

	/** 同一节点或选项内必须唯一；用于跨断线幂等。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Action")
	FName ActionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Action")
	EDialogueItemActionType Type = EDialogueItemActionType::GiveItem;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Action")
	FString ItemId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Action", meta=(ClampMin="1"))
	int64 Count = 1;
};

USTRUCT(BlueprintType)
struct ROBOT_API FDialogueEndEvent
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	EDialogueEndEventType Type = EDialogueEndEventType::Custom;

	/** 音乐配置 ID 或自定义事件 ID。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	FName EventId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	TSoftObjectPtr<USoundBase> Sound;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	TSoftObjectPtr<ULevelSequence> LevelSequence;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	TSoftObjectPtr<UMediaSource> MediaSource;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	FString MediaUrl;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	TSoftClassPtr<UUserWidget> WidgetClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	int32 WidgetZOrder = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|End")
	FString Payload;
};

USTRUCT(BlueprintType)
struct ROBOT_API FDialogueOptionDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Option")
	FName OptionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Option")
	FText Text;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Option")
	FName TargetNodeId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Option")
	FDialogueConditionSet Conditions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Option")
	EDialogueOptionUnavailableBehavior UnavailableBehavior = EDialogueOptionUnavailableBehavior::Hide;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Option")
	TArray<FDialogueItemAction> Actions;
};

USTRUCT(BlueprintType)
struct ROBOT_API FDialogueNodeDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	FName NodeId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	EDialogueNodeType SpeakerType = EDialogueNodeType::NPC;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	FText SpeakerName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	TSoftObjectPtr<UTexture2D> Portrait;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node", meta=(MultiLine="true"))
	FText Content;

	/** 大于 0 且没有可选项时由客户端 C++ 自动请求下一步。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node", meta=(ClampMin="0.0"))
	float AutoAdvanceSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	FName NextNodeId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	TArray<FDialogueOptionDefinition> Options;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	TArray<FDialogueItemAction> OnEnterActions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node")
	bool bEndNode = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dialogue|Node", meta=(EditCondition="bEndNode"))
	TArray<FDialogueEndEvent> EndEvents;
};

/** 只包含允许发给客户端的选项状态。隐藏选项不会出现在数组中。 */
USTRUCT(BlueprintType)
struct ROBOT_API FDialogueOptionView
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	FName OptionId;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	FText Text;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	bool bEnabled = true;
};

/** 当前节点的客户端只读快照。 */
USTRUCT(BlueprintType)
struct ROBOT_API FDialogueNodeView
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	FName DialogueId;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	FName NodeId;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	EDialogueNodeType SpeakerType = EDialogueNodeType::NPC;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	FText SpeakerName;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	TSoftObjectPtr<UTexture2D> Portrait;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	FText Content;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	float AutoAdvanceSeconds = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	TArray<FDialogueOptionView> Options;

	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	bool bEndNode = false;

	/** 当前节点是否存在可由“下一步”请求进入的目标节点。 */
	UPROPERTY(BlueprintReadOnly, Category="Dialogue")
	bool bCanAdvance = false;
};

/** 动作执行器使用的已解析动作，不暴露给资产。 */
struct FResolvedDialogueAction
{
	FString ExecutionKey;
	FDialogueItemAction Action;
};

