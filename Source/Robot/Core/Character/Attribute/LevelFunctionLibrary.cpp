#include "LevelFunctionLibrary.h"

#include "LevelInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogRobotLevelInterface, Log, All);

namespace
{
	ILevelInterface* ResolveLevelInterface(UObject* TargetObject, const TCHAR* FunctionName)
	{
		if (!IsValid(TargetObject))
		{
			UE_LOG(LogRobotLevelInterface, Warning, TEXT("%s failed: TargetObject is invalid."), FunctionName);
			return nullptr;
		}
		if (!TargetObject->GetClass()->ImplementsInterface(ULevelInterface::StaticClass()))
		{
			UE_LOG(LogRobotLevelInterface, Warning, TEXT("%s failed: %s does not implement ULevelInterface."), FunctionName, *TargetObject->GetName());
			return nullptr;
		}
		return Cast<ILevelInterface>(TargetObject);
	}
}

FString ULevelFunctionLibrary::GetSFXKey(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveLevelInterface(TargetObject, TEXT("GetSFXKey")) != nullptr;
	return bSucceeded ? ILevelInterface::Execute_GetSFXKey(TargetObject) : FString();
}

bool ULevelFunctionLibrary::ResetSFX(UObject* TargetObject)
{
	if (!ResolveLevelInterface(TargetObject, TEXT("ResetSFX"))) return false;
	ILevelInterface::Execute_ResetSFX(TargetObject);
	return true;
}

int32 ULevelFunctionLibrary::GetLevel(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveLevelInterface(TargetObject, TEXT("GetLevel")) != nullptr;
	return bSucceeded ? ILevelInterface::Execute_GetLevel(TargetObject) : 0;
}

bool ULevelFunctionLibrary::SetLevel(UObject* TargetObject, const int32 Level, const bool bInit)
{
	if (Level < 0)
	{
		UE_LOG(LogRobotLevelInterface, Warning, TEXT("SetLevel failed: Level must be non-negative."));
		return false;
	}
	if (!ResolveLevelInterface(TargetObject, TEXT("SetLevel"))) return false;
	ILevelInterface::Execute_SetLevel(TargetObject, Level, bInit);
	return true;
}

int32 ULevelFunctionLibrary::GetNextLevel(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveLevelInterface(TargetObject, TEXT("GetNextLevel")) != nullptr;
	return bSucceeded ? ILevelInterface::Execute_GetNextLevel(TargetObject) : 0;
}

bool ULevelFunctionLibrary::IsActivated(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveLevelInterface(TargetObject, TEXT("IsActivated")) != nullptr;
	return bSucceeded && ILevelInterface::Execute_IsActivated(TargetObject);
}

bool ULevelFunctionLibrary::IsMax(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveLevelInterface(TargetObject, TEXT("IsMax")) != nullptr;
	return bSucceeded && ILevelInterface::Execute_IsMax(TargetObject);
}

TArray<FIdCount> ULevelFunctionLibrary::GetNeedItems(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveLevelInterface(TargetObject, TEXT("GetNeedItems")) != nullptr;
	return bSucceeded ? ILevelInterface::Execute_GetNeedItems(TargetObject) : TArray<FIdCount>();
}
