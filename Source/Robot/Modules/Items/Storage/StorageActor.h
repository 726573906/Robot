
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "StorageActor.generated.h"

class UBaseStorageComponent;
class USceneComponent;
struct FStorageItemDatas;
struct FStorageTransferJournal;
class ARobotPlayerState;

UCLASS(Blueprintable)
class ROBOT_API AStorageActor : public ABaseBuilding
{
	GENERATED_BODY()

public:
	AStorageActor();
	/** 仓库存档初始化完成后通知专用建筑扩展。 */
	virtual void OnStorageInitialized(const FStorageItemDatas& InData) {}
	virtual bool CanPutStorageItem(UBaseStorageComponent*, ARobotPlayerState*, int32, int32, int64) const { return true; }
	virtual bool CanTakeStorageItem(UBaseStorageComponent*, ARobotPlayerState*, int32, int64) const { return true; }
	virtual void PrepareStorageDataAfterTransfer(FStorageItemDatas&, const FStorageTransferJournal&) const {}
	virtual bool HasCustomStorageOpen() const { return false; }
	virtual bool Server_OpenStorage(UBaseStorageComponent*, ARobotPlayerState*,
		const TFunction<void(bool)>& = TFunction<void(bool)>()) { return false; }
	virtual void SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId = FString(),
		const FString& InParentUniqueId = FString(), EBuildingState InState = EBuildingState::Building,
		int64 InBuildStartTime = 0, int64 InBuildTime = 0, float InMaxHealth = 1.0f,
		float InCurrentHealth = 1.0f) override;

protected:
	virtual void BeginPlay() override;

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Storage")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	UBaseStorageComponent* StorageComponent;
	virtual void Tick(float DeltaTime) override;
};
