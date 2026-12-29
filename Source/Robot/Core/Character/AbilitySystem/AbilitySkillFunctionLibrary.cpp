#include "AbilitySkillFunctionLibrary.h"

#include "AbilitySkillInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogRobotSkillInterface, Log, All);

namespace
{
	IAbilitySkillInterface* ResolveSkillInterface(UObject* TargetObject, const TCHAR* FunctionName)
	{
		if (!IsValid(TargetObject))
		{
			UE_LOG(LogRobotSkillInterface, Warning, TEXT("%s failed: TargetObject is invalid."), FunctionName);
			return nullptr;
		}
		if (!TargetObject->GetClass()->ImplementsInterface(UAbilitySkillInterface::StaticClass()))
		{
			UE_LOG(LogRobotSkillInterface, Warning, TEXT("%s failed: %s does not implement UAbilitySkillInterface."), FunctionName, *TargetObject->GetName());
			return nullptr;
		}
		return Cast<IAbilitySkillInterface>(TargetObject);
	}

	bool ValidateTag(const FGameplayTag& Tag, const TCHAR* FunctionName)
	{
		if (Tag.IsValid()) return true;
		UE_LOG(LogRobotSkillInterface, Warning, TEXT("%s failed: tag is invalid."), FunctionName);
		return false;
	}
}

bool UAbilitySkillFunctionLibrary::ReqUseSkill(UObject* TargetObject, const FGameplayTag& SkillTag)
{
	if (!ValidateTag(SkillTag, TEXT("ReqUseSkill")) || !ResolveSkillInterface(TargetObject, TEXT("ReqUseSkill"))) return false;
	IAbilitySkillInterface::Execute_Req_UseSkill(TargetObject, SkillTag);
	return true;
}

bool UAbilitySkillFunctionLibrary::IsOnCooldown(UObject* TargetObject, const FGameplayTag& CooldownTag, bool& bSucceeded)
{
	bSucceeded = false;
	if (!ValidateTag(CooldownTag, TEXT("IsOnCooldown")) || !ResolveSkillInterface(TargetObject, TEXT("IsOnCooldown"))) return false;
	bSucceeded = true;
	return IAbilitySkillInterface::Execute_IsOnCooldown(TargetObject, CooldownTag);
}

bool UAbilitySkillFunctionLibrary::ServerSetCooldownEndTime(UObject* TargetObject, const FGameplayTag& CooldownTag, const double EndTime)
{
	if (!ValidateTag(CooldownTag, TEXT("ServerSetCooldownEndTime")) || !FMath::IsFinite(EndTime) || !ResolveSkillInterface(TargetObject, TEXT("ServerSetCooldownEndTime")))
	{
		UE_LOG(LogRobotSkillInterface, Warning, TEXT("ServerSetCooldownEndTime failed: invalid tag, time, or target."));
		return false;
	}
	IAbilitySkillInterface::Execute_Server_SetCooldownEndTime(TargetObject, CooldownTag, EndTime);
	return true;
}

float UAbilitySkillFunctionLibrary::GetCooldownRemaining(UObject* TargetObject, const FGameplayTag& CooldownTag, bool& bSucceeded)
{
	bSucceeded = false;
	if (!ValidateTag(CooldownTag, TEXT("GetCooldownRemaining")) || !ResolveSkillInterface(TargetObject, TEXT("GetCooldownRemaining"))) return 0.0f;
	bSucceeded = true;
	return IAbilitySkillInterface::Execute_GetCooldownRemaining(TargetObject, CooldownTag);
}

float UAbilitySkillFunctionLibrary::GetSkillCD(UObject* TargetObject, const FGameplayTag& CooldownTag, bool& bSucceeded)
{
	bSucceeded = false;
	if (!ValidateTag(CooldownTag, TEXT("GetSkillCD")) || !ResolveSkillInterface(TargetObject, TEXT("GetSkillCD"))) return 0.0f;
	bSucceeded = true;
	return IAbilitySkillInterface::Execute_GetSkillCD(TargetObject, CooldownTag);
}

float UAbilitySkillFunctionLibrary::GetTotalEnergyCapacity(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveSkillInterface(TargetObject, TEXT("GetTotalEnergyCapacity")) != nullptr;
	return bSucceeded ? IAbilitySkillInterface::Execute_GetTotalEnergyCapacity(TargetObject) : 0.0f;
}

bool UAbilitySkillFunctionLibrary::ServerSetTotalEnergyCapacity(UObject* TargetObject, const float EnergyCapacity)
{
	if (!FMath::IsFinite(EnergyCapacity) || EnergyCapacity < 0.0f || !ResolveSkillInterface(TargetObject, TEXT("ServerSetTotalEnergyCapacity")))
	{
		UE_LOG(LogRobotSkillInterface, Warning, TEXT("ServerSetTotalEnergyCapacity failed: invalid energy or target."));
		return false;
	}
	IAbilitySkillInterface::Execute_Server_SetTotalEnergyCapacity(TargetObject, EnergyCapacity);
	return true;
}
