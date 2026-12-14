#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Storage/StorageActor.h"
#include "GarbagePileBuilding.generated.h"

struct FGarbagePileConfig;
struct FItemData;

/** 世界公共垃圾堆；内容、刷新时间和彩蛋次数全部绑定建筑唯一 ID。 */
UCLASS(Blueprintable)
class ROBOT_API AGarbagePileBuilding : public AStorageActor
{
	GENERATED_BODY()

public:
	AGarbagePileBuilding();
	virtual void SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId = FString(),
		const FString& InParentUniqueId = FString(), EBuildingState InState = EBuildingState::Building,
		int64 InBuildStartTime = 0, int64 InBuildTime = 0, float InMaxHealth = 1.0f,
		float InCurrentHealth = 1.0f) override;

	/** 指向 RobotGarbagePileConfigDataAsset 中的配置行。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="GarbagePile|Config")
	FString GarbagePileId;

	virtual bool CanPutStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
		int32 InventorySlot, int32 StorageSlot, int64 Count) const override;
	virtual void PrepareStorageDataAfterTransfer(FStorageItemDatas& Data,
		const FStorageTransferJournal& Journal) const override;
	virtual bool HasCustomStorageOpen() const override { return true; }
	virtual bool Server_OpenStorage(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
		const TFunction<void(bool)>& Callback = TFunction<void(bool)>()) override;

private:
	static constexpr int32 GarbageStorageSlotCount = 30;
	bool GetConfig(FGarbagePileConfig& OutConfig) const;
	int64 GetNow() const;
	bool BuildItems(const TArray<struct FGarbagePileItem>& ConfigItems, TArray<FItemData>& OutItems) const;
};
