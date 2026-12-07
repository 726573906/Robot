#pragma once

#include "CoreMinimal.h"

namespace RobotTaskTypes
{
	ROBOT_API extern const FName HoldItemKillMonster;
	ROBOT_API extern const FName HoldItemTalkNPC;
	ROBOT_API extern const FName CompleteMainTalkNPC;
	ROBOT_API extern const FName SubmitItem;
	ROBOT_API extern const FName KillMonster;
	ROBOT_API extern const FName Build;
	ROBOT_API extern const FName Harvest;
	ROBOT_API extern const FName Purify;
	ROBOT_API extern const FName CompleteDailyCount;
	ROBOT_API extern const FName ReachCurrency;
}

/** Stable server-side gameplay event names consumed by the task system. */
namespace RobotTaskEvents
{
	ROBOT_API extern const FName Kill;
	ROBOT_API extern const FName Building;
	ROBOT_API extern const FName Harvest;
	ROBOT_API extern const FName TalkNPC;
	ROBOT_API extern const FName Purify;
	ROBOT_API extern const FName TaskCompleted;
	ROBOT_API extern const FName DailyCompleted;
	ROBOT_API extern const FName Currency;
}
