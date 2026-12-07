#include "MonsterTags.h"

namespace MonsterTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Movement_Idle, "Monster.Movement.Idle", "Monster idle movement profile");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Movement_Patrol, "Monster.Movement.Patrol", "Monster patrol movement profile");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Movement_Chase, "Monster.Movement.Chase", "Monster chase movement profile");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Movement_Return, "Monster.Movement.Return", "Monster leash-return movement profile");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_TargetAcquired, "Monster.Event.TargetAcquired", "Monster acquired a confirmed target");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_TargetLost, "Monster.Event.TargetLost", "Monster lost its confirmed target");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Stimulus, "Monster.Event.Stimulus", "Monster received a suspicious stimulus");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Damaged, "Monster.Event.Damaged", "Monster received damage");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Attack, "Monster.Event.Attack", "Monster started one attack");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_AttackFinished, "Monster.Event.AttackFinished", "Monster finished one attack");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Event_Died, "Monster.Event.Died", "Monster died");
}
