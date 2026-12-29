#include "AttributeContainerFunctionLibrary.h"

#include "AttributeContainerInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogRobotAttributeInterface, Log, All);

namespace
{
	IAttributeContainerInterface* ResolveAttributeInterface(UObject* TargetObject, const TCHAR* FunctionName)
	{
		if (!IsValid(TargetObject))
		{
			UE_LOG(LogRobotAttributeInterface, Warning, TEXT("%s failed: TargetObject is invalid."), FunctionName);
			return nullptr;
		}
		if (!TargetObject->GetClass()->ImplementsInterface(UAttributeContainerInterface::StaticClass()))
		{
			UE_LOG(LogRobotAttributeInterface, Warning, TEXT("%s failed: %s does not implement UAttributeContainerInterface."), FunctionName, *TargetObject->GetName());
			return nullptr;
		}
		return Cast<IAttributeContainerInterface>(TargetObject);
	}
}

float UAttributeContainerFunctionLibrary::GetXAttr(UObject* TargetObject, const FGameplayTag& Attribute, bool& bSucceeded)
{
	bSucceeded = false;
	if (!Attribute.IsValid())
	{
		UE_LOG(LogRobotAttributeInterface, Warning, TEXT("GetXAttr failed: Attribute is invalid."));
		return 0.0f;
	}
	if (!ResolveAttributeInterface(TargetObject, TEXT("GetXAttr"))) return 0.0f;
	bSucceeded = true;
	return IAttributeContainerInterface::Execute_GetXAttr(TargetObject, Attribute);
}

float UAttributeContainerFunctionLibrary::GetCurrentXAttr(UObject* TargetObject, const FGameplayTag& Attribute, bool& bSucceeded)
{
	bSucceeded = false;
	if (!Attribute.IsValid())
	{
		UE_LOG(LogRobotAttributeInterface, Warning, TEXT("GetCurrentXAttr failed: Attribute is invalid."));
		return 0.0f;
	}
	if (!ResolveAttributeInterface(TargetObject, TEXT("GetCurrentXAttr"))) return 0.0f;
	bSucceeded = true;
	return IAttributeContainerInterface::Execute_GetCurrentXAttr(TargetObject, Attribute);
}

bool UAttributeContainerFunctionLibrary::ServerAddCurrentXAttr(UObject* TargetObject, const FGameplayTag& Attribute, const float Value)
{
	if (!Attribute.IsValid() || !FMath::IsFinite(Value) || !ResolveAttributeInterface(TargetObject, TEXT("ServerAddCurrentXAttr")))
	{
		UE_LOG(LogRobotAttributeInterface, Warning, TEXT("ServerAddCurrentXAttr failed: invalid attribute, value, or target."));
		return false;
	}
	IAttributeContainerInterface::Execute_Server_AddCurrentXAttr(TargetObject, Attribute, Value);
	return true;
}

bool UAttributeContainerFunctionLibrary::CheckDie(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveAttributeInterface(TargetObject, TEXT("CheckDie")) != nullptr;
	return bSucceeded && IAttributeContainerInterface::Execute_CheckDie(TargetObject);
}

bool UAttributeContainerFunctionLibrary::StartDie(UObject* TargetObject)
{
	if (!ResolveAttributeInterface(TargetObject, TEXT("StartDie"))) return false;
	IAttributeContainerInterface::Execute_StartDie(TargetObject);
	return true;
}

bool UAttributeContainerFunctionLibrary::StartHitEffect(UObject* TargetObject)
{
	if (!ResolveAttributeInterface(TargetObject, TEXT("StartHitEffect"))) return false;
	IAttributeContainerInterface::Execute_StartHitEffect(TargetObject);
	return true;
}
