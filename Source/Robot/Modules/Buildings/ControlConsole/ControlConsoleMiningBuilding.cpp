#include "ControlConsoleMiningBuilding.h"
#include "ControlConsoleBuilding.h"

bool AControlConsoleMiningBuilding::CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
	const ABaseBuilding* ParentBuilding, FString& OutReason) const
{
	if (!Super::CanPlaceBuilding(World, Transform, ParentBuilding, OutReason)
		|| !ParentBuilding || !ParentBuilding->IsA<AControlConsoleBuilding>())
	{
		OutReason = TEXT("操控台挖矿机必须直接放置在操控台下。");
		return false;
	}
	return true;
}

FControlConsoleBuildingData AControlConsoleMiningBuilding::GetInitialControlConsoleData() const
{
	FControlConsoleBuildingData Data;
	Data.Type = EControlConsoleBuildingType::Mining;
	Data.ProductionItemId = ProductionItemId;
	Data.ProductionCountPerCycle = FMath::Max<int64>(0, ProductionCountPerCycle);
	Data.ProductionIntervalSeconds = FMath::Max(0.1f, ProductionIntervalSeconds);
	Data.EnergyCostPerCycle = FMath::Max(0.0f, EnergyCostPerCycle);
	return Data;
}
