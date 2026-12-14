#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Storage/StorageActor.h"
#include "BuildingRecyclerBuilding.generated.h"

class ARobotPlayerState;
class UBaseStorageComponent;
class USceneComponent;
struct FItemData;

/** 建筑回收机：输入阶段使用槽 0-9，完成后产物占用固定 25 格仓库。 */
UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API UBuildingRecyclerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBuildingRecyclerComponent();
	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType,
		FActorComponentTickFunction* ThisTickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** 每个建筑实例、每个配方材料的返还概率范围。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="BuildingRecycler|Config", meta=(ClampMin="0.0", ClampMax="1.0"))
	float ReturnProbabilityMin = 0.3f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="BuildingRecycler|Config", meta=(ClampMin="0.0", ClampMax="1.0"))
	float ReturnProbabilityMax = 1.0f;
	/** 命中后，返还数量占配方材料数量的随机比例。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="BuildingRecycler|Config", meta=(ClampMin="0.0", ClampMax="1.0"))
	float ReturnCountRatioMin = 0.3f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="BuildingRecycler|Config", meta=(ClampMin="0.0", ClampMax="1.0"))
	float ReturnCountRatioMax = 1.0f;

	UFUNCTION(BlueprintPure, Category="BuildingRecycler")
	bool IsRecycling() const { return bRecycling; }
	UFUNCTION(BlueprintPure, Category="BuildingRecycler")
	bool HasPendingOutput() const { return bOutputPending; }
	UFUNCTION(BlueprintPure, Category="BuildingRecycler")
	int64 GetRecycleStartUnixSeconds() const { return RecycleStartUnixSeconds; }
	UFUNCTION(BlueprintPure, Category="BuildingRecycler")
	int64 GetRecycleFinishUnixSeconds() const { return RecycleFinishUnixSeconds; }
	UFUNCTION(BlueprintPure, Category="BuildingRecycler")
	int64 GetRemainingRecycleSeconds() const;
	UFUNCTION(BlueprintPure, Category="BuildingRecycler")
	bool Client_CanStartRecycling() const;

	/** 服务器开始一次回收；输入建筑最多 10 个，输出必须能装入剩余仓库格。 */
	bool Server_StartRecycling(ARobotPlayerState* PlayerState);
	void Server_SetRecycleDuration(int64 DurationSeconds) { RecycleDurationSeconds = FMath::Max<int64>(0, DurationSeconds); }
	bool CanPutStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
		int32 InventorySlot, int32 StorageSlot, int64 Count) const;
	bool CanTakeStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
		int32 StorageSlot, int64 Count) const;
	void OnStorageInitialized(const FStorageItemDatas& Data);
	void PrepareStorageDataAfterTransfer(FStorageItemDatas& Data) const;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBuildingRecyclerStateChanged, bool, bActive);
	UPROPERTY(BlueprintAssignable, Category="BuildingRecycler")
	FOnBuildingRecyclerStateChanged OnStateChanged;

private:
	static constexpr int32 StorageSlotCount = 25;
	static constexpr int32 InputSlotCount = 10;
	static const FName RecipeGroup;

	UPROPERTY(ReplicatedUsing=OnRep_Recycling)
	bool bRecycling = false;
	UPROPERTY(Replicated)
	int64 RecycleStartUnixSeconds = 0;
	UPROPERTY(Replicated)
	int64 RecycleFinishUnixSeconds = 0;
	UPROPERTY(Replicated)
	int32 RecycleRandomSeed = 0;
	UPROPERTY(Replicated)
	bool bOutputPending = false;
	int64 RecycleDurationSeconds = 0;
	UFUNCTION()
	void OnRep_Recycling();

	UBaseStorageComponent* GetStorage() const;
	int64 GetNow() const;
	bool HasOutputItems(const TArray<FItemData>& Items) const;
	int64 GetInputCount(const TArray<FItemData>& Items) const;
	bool BuildResult(const TArray<FItemData>& InputItems, int32 Seed, TArray<FItemData>& OutItems) const;
	bool PersistState(bool bActive, int64 Start, int64 Finish, int32 Seed, const TArray<FItemData>* OverrideItems = nullptr);
	void TryCompleteRecycling();
};

/** 复用世界仓库存档和多人访问权限的建筑回收机 Actor。 */
UCLASS(Blueprintable)
class ROBOT_API ABuildingRecyclerBuilding : public AStorageActor
{
	GENERATED_BODY()

public:
	ABuildingRecyclerBuilding();
	virtual void SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId = FString(),
		const FString& InParentUniqueId = FString(), EBuildingState InState = EBuildingState::Building,
		int64 InBuildStartTime = 0, int64 InBuildTime = 0, float InMaxHealth = 1.0f,
		float InCurrentHealth = 1.0f) override;
	virtual void OnStorageInitialized(const FStorageItemDatas& InData) override;
	virtual bool CanPutStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
		int32 InventorySlot, int32 StorageSlot, int64 Count) const override;
	virtual bool CanTakeStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
		int32 StorageSlot, int64 Count) const override;
	virtual void PrepareStorageDataAfterTransfer(FStorageItemDatas& Data,
		const FStorageTransferJournal& Journal) const override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="BuildingRecycler")
	TObjectPtr<UBuildingRecyclerComponent> RecyclerComponent;
};
