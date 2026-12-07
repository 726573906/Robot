#include "GarbagePileConfig.h"

bool FGarbagePileConfig::IsValid(FString* OutError) const
{
	if (OutError) OutError->Reset();
	if (Id.IsEmpty() || RefreshIntervalSeconds < 0 || EasterEggTriggerIntervalSeconds < 0
		|| EasterEggTriggerCount < 0)
	{
		if (OutError) *OutError = TEXT("垃圾堆 Id、刷新间隔或彩蛋次数无效。");
		return false;
	}
	for (const FGarbagePileItem& Item : Items)
	{
		if (!Item.IsValid())
		{
			if (OutError) *OutError = TEXT("垃圾堆普通物品列表存在无效道具。");
			return false;
		}
	}
	if (!EasterEggItemId.IsEmpty() && EasterEggTriggerCount > 0 && EasterEggRewards.IsEmpty())
	{
		if (OutError) *OutError = TEXT("启用彩蛋时必须配置奖励列表。");
		return false;
	}
	for (const FGarbagePileItem& Item : EasterEggRewards)
	{
		if (!Item.IsValid())
		{
			if (OutError) *OutError = TEXT("垃圾堆彩蛋奖励列表存在无效道具。");
			return false;
		}
	}
	return true;
}
