
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "BaseStorageComponent.generated.h"

struct FStorageTransferJournal;

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UBaseStorageComponent : public UInventoryComponent
{
	GENERATED_BODY()

public:
	UBaseStorageComponent();

protected:
	virtual void BeginPlay() override;

public:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	virtual void ServerSaveGame(const FUniqueNetIdRepl& UserId) override;
	/** 设置该仓库的固定槽位数；建筑专用仓库在构造时调用。 */
	void Server_SetStorageSlotCount(int32 SlotCount);
	/** 取得当前仓库存档快照，供带业务状态的建筑扩展使用。 */
	void Server_GetStorageSnapshot(FStorageItemDatas& OutData) const;
	/** 应用仓库存档快照并刷新复制状态。 */
	void Server_ApplyStorageSnapshot(const FStorageItemDatas& Data, const FUniqueNetIdRepl& SaveId);
	/** 在通用转移事务落盘前让专用建筑修正其扩展状态。 */
	void Server_PrepareStorageDataAfterTransfer(FStorageItemDatas& Data, const FStorageTransferJournal& Journal) const;

	virtual void Server_Init(FStorageItemDatas Items, const FUniqueNetIdRepl& SaveId);
	virtual bool Server_IsInitialized() const;
	virtual bool Server_IsWithinAccessRange(const APawn* Pawn) const;
	/** 客户端只读预检查；不代替服务器校验。 */
	UFUNCTION(BlueprintPure, Category="Storage")
	bool Client_IsInitialized() const { return bInitialized && ID >= 0; }
	/** 客户端只读距离预检查；服务器仍会再次校验。 */
	UFUNCTION(BlueprintPure, Category="Storage")
	bool Client_IsWithinAccessRange(const APawn* Pawn) const;
	/** 返回容器允许的最大交互距离。 */
	UFUNCTION(BlueprintPure, Category="Storage")
	float GetMaxAccessDistance() const { return MaxAccessDistance; }
	const FUniqueNetIdRepl& Server_GetStorageSaveId() const;
	const FString& Server_GetBuildingUniqueId() const { return StorageBuildingUniqueId; }
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Storage")
	virtual bool Server_TakeItem(ARobotPlayerState* Picker, int32 Slot, int64 Count);
	/** 自动逐件读条完成后使用；交互距离已在开箱时校验，读条途中移动不再打断。 */
	bool Server_TakeRewardItem(ARobotPlayerState* Picker, int32 Slot, int64 Count,
		const TFunction<void(bool)>& Callback = TFunction<void(bool)>());
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Storage")
	virtual bool Server_Open(ARobotPlayerState* Picker);
	virtual bool Server_OpenForRewardRead(ARobotPlayerState* Picker,
		const TFunction<void(bool)>& Callback);
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Storage")
	virtual bool Server_PutItem(ARobotPlayerState* Picker, int32 InventorySlot, int32 StorageSlot, int64 Count);
	bool Server_IsOpened() const { return bOpened; }
	UPROPERTY(Replicated)
	int32 ID = 0;
	UPROPERTY(Replicated)
	int32 Type = 0;
	UPROPERTY(Replicated)
	bool bOpened = false;
	UPROPERTY(Replicated)
	bool bInitialized = false;
	int32 GetID() const;
	int32 GetType() const;

private:
	FUniqueNetIdRepl StorageSaveId;
	FString StorageBuildingUniqueId;
	FStorageItemDatas ServerDataSnapshot;
	bool bServerInitialized = false;
	UPROPERTY(EditDefaultsOnly, Category="Storage|Security", meta=(ClampMin="50.0", ClampMax="1000.0"))
	float MaxAccessDistance = 300.0f;
};
