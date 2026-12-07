// Fill out your copyright notice in the Description page of Project Settings.

#include "RobotTalentTreeNode.h"

namespace RobotTalentTreeNode
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(TalentTree_Node, "TalentTree.Node", "天赋树节点根类型");

	bool IsTalentTreeNode(const FGameplayTag& Node)
	{
		return Node.IsValid() && Node.MatchesTag(TalentTree_Node);
	}
}
