#include "RandomEventBoxConfig.h"

bool FRandomEventBoxReward::IsValid() const
{
	return !ItemId.IsEmpty() && Count > 0 && Value >= 0;
}

bool FRandomEventBoxConfig::IsValid(FString* OutError) const
{
	const auto Fail = [OutError](const TCHAR* Message)
	{
		if (OutError) *OutError = Message;
		return false;
	};
	if (Id.IsEmpty()) return Fail(TEXT("随机事件盒子配置缺少 Id。"));
	if (Rewards.IsEmpty()) return Fail(TEXT("随机事件盒子至少需要一项奖励。"));
	for (const FRandomEventBoxReward& Reward : Rewards)
	{
		if (!Reward.IsValid()) return Fail(TEXT("随机事件盒子存在无效奖励。"));
	}
	if (!DamageType.IsValid() || !FMath::IsFinite(DamageValue) || DamageValue <= 0.0f)
		return Fail(TEXT("随机事件盒子伤害类型或伤害值无效。"));
	if (!FMath::IsFinite(TriggerProbability) || TriggerProbability < 0.0f || TriggerProbability > 1.0f)
		return Fail(TEXT("随机事件盒子触发概率必须位于 0-1。"));
	if (!FMath::IsFinite(TriggerExtent.X) || !FMath::IsFinite(TriggerExtent.Y)
		|| !FMath::IsFinite(TriggerExtent.Z) || TriggerExtent.X <= 0.0f
		|| TriggerExtent.Y <= 0.0f || TriggerExtent.Z <= 0.0f)
		return Fail(TEXT("随机事件盒子触发范围无效。"));
	if (!FMath::IsFinite(DropHeight) || DropHeight < 0.0f
		|| !FMath::IsFinite(KnockbackHorizontal) || KnockbackHorizontal < 0.0f
		|| !FMath::IsFinite(KnockbackVertical) || KnockbackVertical < 0.0f)
		return Fail(TEXT("随机事件盒子掉落高度或击退参数无效。"));
	return true;
}
