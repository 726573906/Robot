#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Buildings/Data/BuildingRepairData.h"
#include "ControlConsoleBuilding.generated.h"

class ARobotPlayerState;

/** 操控台：所有操控台子建筑的唯一工作入口和状态汇总入口。 */
UCLASS(Blueprintable)
class ROBOT_API AControlConsoleBuilding : public ABaseBuilding
{
	GENERATED_BODY()

public:
	AControlConsoleBuilding();
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Building|ControlConsole|Placement",
		meta=(ClampMin="1.0"))
	FVector ClearPlacementExtent = FVector(100.0f);
	virtual void Tick(float DeltaSeconds) override;
	virtual bool CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
		const ABaseBuilding* ParentBuilding, FString& OutReason) const override;
	virtual FControlConsoleBuildingData GetInitialControlConsoleData() const override;

	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	bool CanToggleWork() const;
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Building|ControlConsole")
	bool SetWorkEnabled(bool bEnabled);
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	bool IsWorkEnabled() const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	float GetStoredEnergy() const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	float GetEnergyCapacity() const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	bool HasEnergyBuilding() const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	bool HasStorageBuilding() const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	bool AreAllChildBuildingsComplete() const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole|Storage")
	TArray<FItemData> GetStoredItems() const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole|Storage")
	int32 GetStorageSlotCapacity() const;
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Building|ControlConsole|Storage")
	bool Server_PutStoredItem(ARobotPlayerState* PlayerState, int32 InventorySlot, int64 Count);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Building|ControlConsole|Storage")
	bool Server_TakeStoredItem(ARobotPlayerState* PlayerState, const FString& ItemId, int64 Count);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Building|ControlConsole")
	bool Server_SubmitEnergyItem(ARobotPlayerState* PlayerState, int32 InventorySlot, int64 Count);
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	bool CanPlaceChildBuilding(const FString& ItemId, const FTransform& Transform,
		const FString& OwnerUserId) const;
	UFUNCTION(BlueprintPure, Category="Building|ControlConsole")
	bool CanDismantleChildBuilding(const FString& ChildUniqueId, const FString& OwnerUserId) const;
	bool CanRepairChildBuilding(const FString& ChildUniqueId,
		const TArray<FBuildingRepairItemRequest>& Requests) const;
	void Server_StartChildRepair(const FUniqueNetIdRepl& UserId, const FString& ChildUniqueId,
		const TArray<FBuildingRepairItemRequest>& Requests, TFunction<void(bool)> Callback);
	void Server_DismantleChild(const FUniqueNetIdRepl& UserId, const FString& ChildUniqueId,
		int32 InventorySlot, TFunction<void(bool)> Callback);
	void Server_TickControlConsole(float DeltaSeconds);

private:
	/** 只在工作中的操控台内存中累计小数秒；完成一个周期才写回世界存档，避免每帧标脏和复制。 */
	TMap<FString, float> RuntimeProductionElapsed;
};
