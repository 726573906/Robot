// Fill out your copyright notice in the Description page of Project Settings.


#include "DataAssetSubsystem.h"

#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"

void UDataAssetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UDataAssetSubsystem::Deinitialize()
{
	LoadedAssets.Reset();
	bInit = false;
	bLoadRequested = false;
	Super::Deinitialize();
}

void UDataAssetSubsystem::Init()
{
	if (bInit)
	{
		DataAssetLoaded.Broadcast();
		return;
	}
	if (bLoadRequested)
	{
		return;
	}

	bLoadRequested = true;
	// 绑定扫描完成事件，确保在扫描完成后进行后续操作
	UAssetManager::CallOrRegister_OnCompletedInitialScan(
		FSimpleMulticastDelegate::FDelegate::CreateUObject(this, &UDataAssetSubsystem::LoadDataAssetAsync));
}

void UDataAssetSubsystem::LoadDataAssetAsync()
{
	if (!bInit)
	{
		UAssetManager& AssetManager = UAssetManager::Get();
		TArray<FPrimaryAssetId> AssetIds;
		if (AssetManager.GetPrimaryAssetIdList(UDataAssetName::GetRobotAssetType(), AssetIds) && AssetIds.Num() > 0)
		{
			// 开始异步加载，完成时回调 OnDataAssetLoaded
			AssetManager.LoadPrimaryAssets(AssetIds, TArray<FName>(), FStreamableDelegate::CreateUObject(this, &UDataAssetSubsystem::OnDataAssetLoaded));
			return;
		}

		// 空配置也必须完成初始化，否则所有等待方都会永久挂起。
		OnDataAssetLoaded();
	}
}

void UDataAssetSubsystem::OnDataAssetLoaded()
{
	if (!bInit)
	{
		bLoadRequested = false;
		bInit = true;
		// 使用已加载的资产
		UAssetManager& AssetManager = UAssetManager::Get();
		TArray<FPrimaryAssetId> AssetIds;
		AssetManager.GetPrimaryAssetIdList(UDataAssetName::GetRobotAssetType(), AssetIds);

		for (const FPrimaryAssetId& AssetId : AssetIds)
		{
			if (UObject* LoadedAsset = AssetManager.GetPrimaryAssetObject(AssetId))
			{
				LoadedAssets.Add(AssetId, LoadedAsset);
			}
		}
		DataAssetLoaded.Broadcast();
	}
}
