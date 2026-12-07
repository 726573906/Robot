
#pragma once

#include "CoreMinimal.h"
#include "DataAssetName.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "DataAssetSubsystem.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UDataAssetSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FDataAssetLoaded);

	FDataAssetLoaded DataAssetLoaded;

	template <typename T>
	bool GetConfigDataAsset(const FName& DataAssetName, T* & ConfigDataAsset);

	void Init();

private:
	void LoadDataAssetAsync();
	void OnDataAssetLoaded();

	bool bInit = false;
	bool bLoadRequested = false;

	UPROPERTY(Transient)
	TMap<FPrimaryAssetId, UObject*> LoadedAssets;
};

template <typename T>
bool UDataAssetSubsystem::GetConfigDataAsset(const FName& DataAssetName, T* & ConfigDataAsset)
{
	FPrimaryAssetId AssetId = FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), DataAssetName);
	if (const auto ConfigAsset = LoadedAssets.Find(AssetId))
	{
		ConfigDataAsset = Cast<T>(*ConfigAsset);
		return true;
	}
	return false;
}
