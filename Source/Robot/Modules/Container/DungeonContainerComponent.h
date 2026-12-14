#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Chest/TreasureChestComponent.h"
#include "DungeonContainerComponent.generated.h"

/** 副本容器只配置唯一 ID；副本、模板和刷新概率均从容器配置资产解析。 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UDungeonContainerComponent : public UTreasureChestComponent
{
	GENERATED_BODY()

public:
	virtual bool Server_Open(ARobotPlayerState* Picker) override;
	virtual bool Server_OpenForRewardRead(ARobotPlayerState* Picker,
		const TFunction<void(bool)>& Callback) override;
	virtual bool Server_TakeItem(ARobotPlayerState* Picker, int32 Slot, int64 Count) override;
	virtual bool Server_TakeRewardItem(ARobotPlayerState* Picker, int32 Slot, int64 Count,
		const TFunction<void(bool)>& Callback = TFunction<void(bool)>()) override;
	virtual bool Server_PutItem(ARobotPlayerState* Picker, int32 InventorySlot, int32 StorageSlot, int64 Count) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
