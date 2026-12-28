#include "ControlConsoleStorageBuilding.h"
#include "ControlConsoleBuilding.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"

bool AControlConsoleStorageBuilding::CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
	const ABaseBuilding* ParentBuilding, FString& OutReason) const
{
	if (!Super::CanPlaceBuilding(World, Transform, ParentBuilding, OutReason)
		|| !ParentBuilding || !ParentBuilding->IsA<AControlConsoleBuilding>())
	{
		OutReason = TEXT("操控台储物箱必须直接放置在操控台下。");
		return false;
	}
	return true;
}

FControlConsoleBuildingData AControlConsoleStorageBuilding::GetInitialControlConsoleData() const
{
	FControlConsoleBuildingData Data;
	Data.Type = EControlConsoleBuildingType::Storage;
	Data.StorageSlotCount = FMath::Max(1, StorageSlotCount);
	return Data;
}

int32 AControlConsoleStorageBuilding::GetStoredSlotCount() const
{
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	FBuildingData Data;
	int32 ItemValue = 0;
	return Manager && Manager->GetBuildingDataByUniqueId(GetUniqueId(), Data, ItemValue)
		? Data.ControlConsoleData.StoredItems.Num() : 0;
}
