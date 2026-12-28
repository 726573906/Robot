#include "ControlConsoleEnergyBuilding.h"
#include "ControlConsoleBuilding.h"

bool AControlConsoleEnergyBuilding::CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
	const ABaseBuilding* ParentBuilding, FString& OutReason) const
{
	if (!Super::CanPlaceBuilding(World, Transform, ParentBuilding, OutReason)
		|| !ParentBuilding || !ParentBuilding->IsA<AControlConsoleBuilding>())
	{
		OutReason = TEXT("操控台能源建筑必须直接放置在操控台下。");
		return false;
	}
	return true;
}

FControlConsoleBuildingData AControlConsoleEnergyBuilding::GetInitialControlConsoleData() const
{
	FControlConsoleBuildingData Data;
	Data.Type = EControlConsoleBuildingType::Energy;
	Data.EnergyCapacity = FMath::Max(0.0f, EnergyCapacity);
	Data.EnergyPerItem = FMath::Max(0.001f, EnergyPerItem);
	Data.EnergyItemId = EnergyItemId;
	return Data;
}
