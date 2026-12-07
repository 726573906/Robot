
#pragma once

#include "NativeGameplayTags.h"

/**
 * 天赋节点 GameplayTag 根类型。
 * 具体业务节点使用 TalentTree.Node.* 子标签，并由项目配置表维护；当前不预设未明确的业务节点。
 */
namespace RobotTalentTreeNode
{
	ROBOT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TalentTree_Node);

	ROBOT_API bool IsTalentTreeNode(const FGameplayTag& Node);
}
