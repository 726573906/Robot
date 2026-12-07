#include "TaskTypes.h"

namespace RobotTaskTypes
{
	const FName HoldItemKillMonster(TEXT("HoldItemKillMonster"));
	const FName HoldItemTalkNPC(TEXT("HoldItemTalkNPC"));
	const FName CompleteMainTalkNPC(TEXT("CompleteMainTalkNPC"));
	const FName SubmitItem(TEXT("SubmitItem"));
	const FName KillMonster(TEXT("KillMonster"));
	const FName Build(TEXT("Build"));
	const FName Harvest(TEXT("Harvest"));
	const FName Purify(TEXT("Purify"));
	const FName CompleteDailyCount(TEXT("CompleteDailyCount"));
	const FName ReachCurrency(TEXT("ReachCurrency"));
}

namespace RobotTaskEvents
{
	const FName Kill(TEXT("Kill"));
	const FName Building(TEXT("Building"));
	const FName Harvest(TEXT("Harvest"));
	const FName TalkNPC(TEXT("TalkNPC"));
	const FName Purify(TEXT("Purify"));
	const FName TaskCompleted(TEXT("TaskCompleted"));
	const FName DailyCompleted(TEXT("DailyCompleted"));
	const FName Currency(TEXT("Currency"));
}
