#include "RobotRepairTags.h"

namespace RobotRepairTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(RepairType_CoreItem,
		"Robot.Repair.Type.CoreItem", "Timed repair for a damaged mechanical-core item.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(RepairType_PlayerAttribute,
		"Robot.Repair.Type.PlayerAttribute", "Timed repair for a player's current attribute.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(RepairOperation_StartCore,
		"Robot.Repair.Operation.StartCore", "Request to start a core-item repair task.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(RepairOperation_StartPlayerAttribute,
		"Robot.Repair.Operation.StartPlayerAttribute", "Request to start a player-attribute repair task.");

	bool IsRepairType(const FGameplayTag& Tag)
	{
		return Tag == RepairType_CoreItem || Tag == RepairType_PlayerAttribute;
	}
}
