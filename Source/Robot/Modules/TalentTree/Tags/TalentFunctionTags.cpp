#include "TalentFunctionTags.h"

namespace TalentFunctionTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(CoreSlots, "TalentTree.Function.CoreSlots", "可安装核心槽位数");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(InventorySlots, "TalentTree.Function.InventorySlots", "额外背包格子数");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BaseAttribute, "TalentTree.Function.BaseAttribute", "基础属性贡献");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DataParsingLevel, "TalentTree.Function.DataParsingLevel", "数据解析等级");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(MoveSpeed, "TalentTree.Function.MoveSpeed", "移动速度贡献");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(CarryCapacity, "TalentTree.Function.CarryCapacity", "负重上限贡献");

	bool IsTalentFunction(const FGameplayTag Tag)
	{
		return Tag == CoreSlots || Tag == InventorySlots || Tag == BaseAttribute
			|| Tag == DataParsingLevel || Tag == MoveSpeed || Tag == CarryCapacity;
	}
}
