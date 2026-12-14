
#pragma once

#include "CoreMinimal.h"
#include "Data/TreasureChestData.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "TreasureChestComponent.generated.h"

class ARobotPlayerState;

USTRUCT(BlueprintType)
struct FTreasureChestOpenItemRequirement
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString ItemId;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="1"))
	int64 Count = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bConsumeOnOpen = false;
};

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UTreasureChestComponent : public UInventoryComponent
{
	GENERATED_BODY()

public:
	UTreasureChestComponent();

	UPROPERTY(EditInstanceOnly, Replicated, Category="Config")
	FString UniqueId;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

public:
	virtual void ServerSaveGame(const FUniqueNetIdRepl& UserId) override;

	void Server_Init(const FTreasureChestData& ServiceItem);
	/** 动态生成的尸体/容器在 BeginPlay 前写入初始奖励；宝箱子系统加载完成后会持久化。 */
	void Server_SetInitialData(const FTreasureChestData& ServiceItem);
	bool Server_ConsumeInitialData(FTreasureChestData& OutData);
	void Server_SetAllowDeposits(bool bInAllowDeposits) { bAllowDeposits = bInAllowDeposits; }
	bool Server_IsInitialized() const;
	bool Server_IsWithinAccessRange(const APawn* Pawn) const;
	/** 客户端只读预检查；不代替服务器校验。 */
	UFUNCTION(BlueprintPure, Category="TreasureChest|Access")
	bool Client_IsInitialized() const { return bInit && !UniqueId.IsEmpty(); }
	/** 在客户端处理 Client_IsWithinAccessRange 结果。 */
	UFUNCTION(BlueprintPure, Category="TreasureChest|Access")
	bool Client_IsWithinAccessRange(const APawn* Pawn) const;
	/** 查询或计算 GetMaxAccessDistance。 */
	UFUNCTION(BlueprintPure, Category="TreasureChest|Access")
	float GetMaxAccessDistance() const { return MaxAccessDistance; }
	const FString& GetTreasureChestId() const { return UniqueId; }
	bool Server_IsOpened() const { return bOpened; }
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="TreasureChest|Access")
	virtual bool Server_Open(ARobotPlayerState* Picker);
	virtual bool Server_OpenForRewardRead(ARobotPlayerState* Picker,
		const TFunction<void(bool)>& Callback);

	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="TreasureChest|Access")
	bool Server_CheckOpenRequirements(ARobotPlayerState* Picker, FText& OutFailureReason) const;
	virtual bool Server_CheckOpenRequirements_Implementation(ARobotPlayerState* Picker, FText& OutFailureReason) const;
	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="TreasureChest|Access")
	bool Server_GetOpenItemRequirement(ARobotPlayerState* Picker,
		FTreasureChestOpenItemRequirement& OutRequirement) const;
	virtual bool Server_GetOpenItemRequirement_Implementation(ARobotPlayerState* Picker,
		FTreasureChestOpenItemRequirement& OutRequirement) const;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="TreasureChest")
	virtual bool Server_TakeItem(ARobotPlayerState* Picker, int32 Slot, int64 Count);
	/** 自动逐件读条完成后使用；交互距离已在开箱时校验，读条途中移动不再打断。 */
	virtual bool Server_TakeRewardItem(ARobotPlayerState* Picker, int32 Slot, int64 Count,
		const TFunction<void(bool)>& Callback = TFunction<void(bool)>());
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="TreasureChest")
	virtual bool Server_PutItem(ARobotPlayerState* Picker, int32 InventorySlot, int32 StorageSlot, int64 Count);

	UPROPERTY(Replicated)
	bool bInit = false;
	UPROPERTY(Replicated)
	bool bOpened = false;

private:
	static constexpr float MaxAccessDistance = 300.0f;
	FTreasureChestData PendingInitialData;
	bool bHasPendingInitialData = false;
	bool bAllowDeposits = true;
};
