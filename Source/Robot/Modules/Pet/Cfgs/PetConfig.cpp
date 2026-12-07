#include "PetConfig.h"

bool FPetConfig::IsValid(FString* OutError) const
{
	const bool bValid = !Id.IsEmpty() && AppearanceActorClass.IsValid()
		&& FMath::IsFinite(FollowDistance) && FollowDistance > 0.0f
		&& FMath::IsFinite(StopDistance) && StopDistance > 0.0f && StopDistance <= FollowDistance
		&& FMath::IsFinite(TeleportDistance) && TeleportDistance > FollowDistance
		&& FMath::IsFinite(SpawnDistance) && SpawnDistance >= 0.0f
		&& FMath::IsFinite(AcceptanceRadius) && AcceptanceRadius > 0.0f
		&& FMath::IsFinite(FollowUpdateInterval) && FollowUpdateInterval >= 0.05f
		&& FMath::IsFinite(MaxWalkSpeed) && MaxWalkSpeed > 0.0f;
	if (!bValid && OutError)
	{
		*OutError = TEXT("宠物 ID、外观类或跟随距离/时间参数无效。");
	}
	return bValid;
}

bool FPetEventConfig::IsValid(FString* OutError) const
{
	const bool bValid = !Id.IsNone() && !Text.IsEmpty()
		&& FMath::IsFinite(CooldownSeconds) && CooldownSeconds >= 0.0f
		&& FMath::IsFinite(DisplayDurationSeconds) && DisplayDurationSeconds > 0.0f;
	if (!bValid && OutError)
	{
		*OutError = TEXT("宠物事件 ID、文本、冷却或显示时间无效。");
	}
	return bValid;
}
