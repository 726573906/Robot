#include "BuildingFunctionLibrary.h"

#include "BuildingInteractionInterface.h"

DEFINE_LOG_CATEGORY_STATIC(LogRobotBuildingInterface, Log, All);

namespace
{
	IBuildingInteractionInterface* ResolveBuildingInterface(UObject* TargetObject, const TCHAR* FunctionName)
	{
		if (!IsValid(TargetObject))
		{
			UE_LOG(LogRobotBuildingInterface, Warning, TEXT("%s failed: TargetObject is invalid."), FunctionName);
			return nullptr;
		}
		if (!TargetObject->GetClass()->ImplementsInterface(UBuildingInteractionInterface::StaticClass()))
		{
			UE_LOG(LogRobotBuildingInterface, Warning, TEXT("%s failed: %s does not implement UBuildingInteractionInterface."), FunctionName, *TargetObject->GetName());
			return nullptr;
		}
		return Cast<IBuildingInteractionInterface>(TargetObject);
	}
}

FString UBuildingFunctionLibrary::GetUniqueId(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("GetUniqueId")) != nullptr;
	return bSucceeded ? IBuildingInteractionInterface::Execute_Building_GetUniqueId(TargetObject) : FString();
}

FString UBuildingFunctionLibrary::GetParentUniqueId(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("GetParentUniqueId")) != nullptr;
	return bSucceeded ? IBuildingInteractionInterface::Execute_Building_GetParentUniqueId(TargetObject) : FString();
}

EBuildingState UBuildingFunctionLibrary::GetBuildingState(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("GetBuildingState")) != nullptr;
	return bSucceeded ? IBuildingInteractionInterface::Execute_Building_GetState(TargetObject) : EBuildingState::Building;
}

void UBuildingFunctionLibrary::GetHealth(UObject* TargetObject, float& OutCurrentHealth, float& OutMaxHealth, bool& bSucceeded)
{
	OutCurrentHealth = 0.0f;
	OutMaxHealth = 0.0f;
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("GetHealth")) != nullptr;
	if (!bSucceeded) return;
	OutCurrentHealth = IBuildingInteractionInterface::Execute_Building_GetCurrentHealth(TargetObject);
	OutMaxHealth = IBuildingInteractionInterface::Execute_Building_GetMaxHealth(TargetObject);
	bSucceeded = FMath::IsFinite(OutCurrentHealth) && FMath::IsFinite(OutMaxHealth);
	if (!bSucceeded) UE_LOG(LogRobotBuildingInterface, Warning, TEXT("GetHealth failed: non-finite health returned."));
}

EBuildingHealthState UBuildingFunctionLibrary::GetHealthState(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("GetHealthState")) != nullptr;
	return bSucceeded ? IBuildingInteractionInterface::Execute_Building_GetHealthState(TargetObject) : EBuildingHealthState::Damaged;
}

bool UBuildingFunctionLibrary::CanRepair(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("CanRepair")) != nullptr;
	return bSucceeded && IBuildingInteractionInterface::Execute_Building_CanRepair(TargetObject);
}

bool UBuildingFunctionLibrary::IsRepairing(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("IsRepairing")) != nullptr;
	return bSucceeded && IBuildingInteractionInterface::Execute_Building_IsRepairing(TargetObject);
}

bool UBuildingFunctionLibrary::CanInteract(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("CanInteract")) != nullptr;
	return bSucceeded && IBuildingInteractionInterface::Execute_Building_CanInteract(TargetObject);
}

FBuildingRepairData UBuildingFunctionLibrary::GetRepairData(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("GetRepairData")) != nullptr;
	return bSucceeded ? IBuildingInteractionInterface::Execute_Building_GetRepairData(TargetObject) : FBuildingRepairData();
}

FControlConsoleBuildingData UBuildingFunctionLibrary::GetControlConsoleData(UObject* TargetObject, bool& bSucceeded)
{
	bSucceeded = ResolveBuildingInterface(TargetObject, TEXT("GetControlConsoleData")) != nullptr;
	return bSucceeded ? IBuildingInteractionInterface::Execute_Building_GetControlConsoleData(TargetObject) : FControlConsoleBuildingData();
}
