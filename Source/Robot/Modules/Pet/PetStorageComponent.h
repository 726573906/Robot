#pragma once

#include "Robot/Modules/Items/BaseStorageComponent.h"
#include "PetStorageComponent.generated.h"

class APetActor;

/** 背包宠物专用 25 格容器；内容归玩家 Pet 存档，访问权限与世界仓库一致。 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UPetStorageComponent : public UBaseStorageComponent
{
	GENERATED_BODY()

public:
	UPetStorageComponent();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	virtual bool Server_RebuildInventorySize() override;

	/** 由宠物 Actor 初始化；不删除已存在的玩家宠物仓库内容。 */
	bool Server_InitPetStorage(ARobotPlayerState* OwnerPlayerState, int32 InCoreSlotIndex,
		const FString& InPetId);
	UFUNCTION(BlueprintPure, Category="Pet|Storage")
	int32 GetPetStorageSlotCount() const { return StorageSlotCount; }
	int32 GetCoreSlotIndex() const { return CoreSlotIndex; }
	const FUniqueNetIdRepl& GetOwnerUserId() const { return OwnerUserId; }
	const FString& GetOwnerPlayerAccountId() const { return OwnerPlayerAccountId; }
	const FString& GetPetId() const { return PetId; }

private:
	static constexpr int32 StorageSlotCount = 25;
	int32 CoreSlotIndex = INDEX_NONE;
	FUniqueNetIdRepl OwnerUserId;
	UPROPERTY(Replicated)
	FString OwnerPlayerAccountId;
	FString PetId;
};
