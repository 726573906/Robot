#include "DialogueAsset.h"

namespace
{
	bool ValidateConditions(const FDialogueConditionSet& Conditions)
	{
		TSet<FString> Items;
		TSet<FName> CompletedDialogueIds;
		TSet<FName> TriggeredDialogueIds;
		for (const FDialogueItemRequirement& Item : Conditions.RequiredItems)
		{
			if (Item.ItemId.IsEmpty() || Item.Count <= 0 || Items.Contains(Item.ItemId)) return false;
			Items.Add(Item.ItemId);
		}
		for (const FName Id : Conditions.RequiredCompletedDialogueIds)
		{
			if (Id.IsNone() || CompletedDialogueIds.Contains(Id)) return false;
			CompletedDialogueIds.Add(Id);
		}
		for (const FName Id : Conditions.RequiredTriggeredDialogueIds)
		{
			if (Id.IsNone() || TriggeredDialogueIds.Contains(Id)) return false;
			TriggeredDialogueIds.Add(Id);
		}
		return true;
	}

	bool ValidateActions(const TArray<FDialogueItemAction>& Actions)
	{
		TSet<FName> Ids;
		for (const FDialogueItemAction& Action : Actions)
		{
			if (Action.ActionId.IsNone() || Action.ItemId.IsEmpty() || Action.Count <= 0
				|| Ids.Contains(Action.ActionId)
				|| (Action.Type != EDialogueItemActionType::GiveItem
					&& Action.Type != EDialogueItemActionType::TakeItem)) return false;
			Ids.Add(Action.ActionId);
		}
		return true;
	}

	bool ValidateEndEvents(const TArray<FDialogueEndEvent>& Events)
	{
		for (const FDialogueEndEvent& Event : Events)
		{
			switch (Event.Type)
			{
			case EDialogueEndEventType::PlaySound:
				if (Event.Sound.IsNull()) return false;
				break;
			case EDialogueEndEventType::PlayMusic:
				if (Event.EventId.IsNone() && Event.Sound.IsNull()) return false;
				break;
			case EDialogueEndEventType::PlayLevelSequence:
				if (Event.LevelSequence.IsNull()) return false;
				break;
			case EDialogueEndEventType::PlayVideo:
				if (Event.MediaSource.IsNull() && Event.MediaUrl.IsEmpty()) return false;
				break;
			case EDialogueEndEventType::OpenWidget:
				if (Event.WidgetClass.IsNull()) return false;
				break;
			case EDialogueEndEventType::Custom:
				if (Event.EventId.IsNone()) return false;
				break;
			default:
				return false;
			}
		}
		return true;
	}
}

FPrimaryAssetId UDialogueAsset::GetPrimaryAssetId() const
{
	return DialogueId.IsNone() ? FPrimaryAssetId() : FPrimaryAssetId(TEXT("RobotDialogue"), DialogueId);
}

const FDialogueNodeDefinition* UDialogueAsset::FindNode(const FName NodeId) const
{
	return Nodes.FindByPredicate([NodeId](const FDialogueNodeDefinition& Node)
	{
		return Node.NodeId == NodeId;
	});
}

bool UDialogueAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (DialogueId.IsNone() || GroupId.IsNone() || EntryNodeId.IsNone() || Nodes.IsEmpty()
		|| !FMath::IsFinite(SelectionWeight) || SelectionWeight <= 0.0f
		|| !ValidateConditions(TriggerConditions))
	{
		OutError = TEXT("对话基础配置、触发条件或选择权重无效。");
		return false;
	}
	if (TriggerConditions.RequiredCompletedDialogueIds.Contains(DialogueId)
		|| TriggerConditions.RequiredTriggeredDialogueIds.Contains(DialogueId))
	{
		OutError = TEXT("对话不能把自身作为前置条件。");
		return false;
	}

	TSet<FName> NodeIds;
	bool bHasEndNode = false;
	for (const FDialogueNodeDefinition& Node : Nodes)
	{
		if (Node.NodeId.IsNone() || NodeIds.Contains(Node.NodeId)
			|| !FMath::IsFinite(Node.AutoAdvanceSeconds) || Node.AutoAdvanceSeconds < 0.0f
			|| !ValidateActions(Node.OnEnterActions) || !ValidateEndEvents(Node.EndEvents)
			|| (Node.Content.IsEmpty())
			|| (Node.bEndNode && (!Node.NextNodeId.IsNone() || !Node.Options.IsEmpty()))
			|| (Node.bEndNode && Node.AutoAdvanceSeconds > 0.0f)
			|| (!Node.bEndNode && !Node.EndEvents.IsEmpty())
			|| (!Node.Options.IsEmpty() && !Node.NextNodeId.IsNone())
			|| (!Node.Options.IsEmpty() && Node.AutoAdvanceSeconds > 0.0f))
		{
			OutError = FString::Printf(TEXT("对话节点配置无效：%s"), *Node.NodeId.ToString());
			return false;
		}
		NodeIds.Add(Node.NodeId);
		bHasEndNode |= Node.bEndNode;

		TSet<FName> OptionIds;
		for (const FDialogueOptionDefinition& Option : Node.Options)
		{
			if (Option.OptionId.IsNone() || Option.TargetNodeId.IsNone()
				|| Option.Text.IsEmpty()
				|| OptionIds.Contains(Option.OptionId) || !ValidateConditions(Option.Conditions)
				|| !ValidateActions(Option.Actions)
				|| (Option.UnavailableBehavior != EDialogueOptionUnavailableBehavior::Hide
					&& Option.UnavailableBehavior != EDialogueOptionUnavailableBehavior::Disable))
			{
				OutError = FString::Printf(TEXT("对话选项配置无效：Node=%s Option=%s"),
					*Node.NodeId.ToString(), *Option.OptionId.ToString());
				return false;
			}
			OptionIds.Add(Option.OptionId);
		}
	}

	if (!NodeIds.Contains(EntryNodeId))
	{
		OutError = TEXT("入口节点不存在。");
		return false;
	}
	if (!bHasEndNode)
	{
		OutError = TEXT("对话资产至少需要一个结束节点。");
		return false;
	}
	for (const FDialogueNodeDefinition& Node : Nodes)
	{
		if (!Node.NextNodeId.IsNone() && !NodeIds.Contains(Node.NextNodeId))
		{
			OutError = FString::Printf(TEXT("下一节点不存在：%s"), *Node.NextNodeId.ToString());
			return false;
		}
		for (const FDialogueOptionDefinition& Option : Node.Options)
		{
			if (!NodeIds.Contains(Option.TargetNodeId))
			{
				OutError = FString::Printf(TEXT("选项目标节点不存在：%s"), *Option.TargetNodeId.ToString());
				return false;
			}
		}
		if (!Node.bEndNode && Node.NextNodeId.IsNone() && Node.Options.IsEmpty())
		{
			OutError = FString::Printf(TEXT("非结束节点没有下一步：%s"), *Node.NodeId.ToString());
			return false;
		}
	}

	// 资产中未从入口节点可达的节点无法被玩家访问，直接拒绝以免留下隐性死内容。
	TSet<FName> ReachableNodeIds;
	TArray<FName> PendingNodeIds;
	PendingNodeIds.Add(EntryNodeId);
	while (!PendingNodeIds.IsEmpty())
	{
		const FName NodeId = PendingNodeIds.Pop(EAllowShrinking::No);
		if (ReachableNodeIds.Contains(NodeId)) continue;
		const FDialogueNodeDefinition* Node = FindNode(NodeId);
		if (!Node) continue;
		ReachableNodeIds.Add(NodeId);
		if (!Node->NextNodeId.IsNone()) PendingNodeIds.Add(Node->NextNodeId);
		for (const FDialogueOptionDefinition& Option : Node->Options)
		{
			PendingNodeIds.Add(Option.TargetNodeId);
		}
	}
	if (ReachableNodeIds.Num() != NodeIds.Num())
	{
		OutError = TEXT("对话资产包含从入口节点不可达的节点。");
		return false;
	}
	return true;
}

