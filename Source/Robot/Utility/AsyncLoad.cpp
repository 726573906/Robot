// Fill out your copyright notice in the Description page of Project Settings.


#include "AsyncLoad.h"
void UAsyncLoad::AsyncLoadClass(const FSoftClassPath& ClassPath, TFunction<void(UClass*)> OnLoaded)
{
	if (ClassPath.IsValid())
	{
		if (auto Object = Cast<UClass>(ClassPath.ResolveObject()))
		{
			OnLoaded(Object);
		}
		else
		{
			FStreamableManager& Streamer = UAssetManager::GetStreamableManager();
			auto Handle = Streamer.RequestAsyncLoad(ClassPath, [ClassPath,OnLoaded]()
			{
				OnLoaded(Cast<UClass>(ClassPath.ResolveObject()));
			});
		}
	}
	else
	{
		OnLoaded(nullptr);
	}
}


void UAsyncLoad::AsyncLoadAsset(const FSoftObjectPath& AssetPath, FGetAssetDelegate OnLoaded, UObject* InData)
{
	if (AssetPath.IsValid())
	{
		if (auto Object = AssetPath.ResolveObject())
		{
			OnLoaded.ExecuteIfBound(InData, Object);
		}
		else
		{
			FStreamableManager& Streamer = UAssetManager::GetStreamableManager();
			bool IsRooted = false;
			if (InData)
			{
				IsRooted = InData->IsRooted();
				if (!IsRooted)
				{
					InData->AddToRoot();
				}
			}
			auto Handle = Streamer.RequestAsyncLoad(AssetPath, [AssetPath,OnLoaded, InData,IsRooted]()
			{
				auto Object = AssetPath.ResolveObject();
				if (InData && !IsRooted)
				{
					InData->RemoveFromRoot();
				}
				OnLoaded.ExecuteIfBound(InData, Object);
			});
		}
	}
	else
	{
		OnLoaded.ExecuteIfBound(InData, nullptr);
	}
}

void UAsyncLoad::AsyncLoadClass(const FSoftClassPath& ClassPath, FGetClassDelegate OnLoaded, UObject* InData)
{
	if (ClassPath.IsValid())
	{
		if (auto Object = Cast<UClass>(ClassPath.ResolveObject()))
		{
			OnLoaded.ExecuteIfBound(InData, Object);
		}
		else
		{
			FStreamableManager& Streamer = UAssetManager::GetStreamableManager();
			bool IsRooted = false;
			if (InData)
			{
				IsRooted = InData->IsRooted();
				if (!IsRooted)
				{
					InData->AddToRoot();
				}
			}
			auto Handle = Streamer.RequestAsyncLoad(ClassPath, [ClassPath,OnLoaded, InData,IsRooted]()
			{
				auto Object = Cast<UClass>(ClassPath.ResolveObject());
				if (InData && !IsRooted)
				{
					InData->RemoveFromRoot();
				}
				OnLoaded.ExecuteIfBound(InData, Object);
			});
		}
	}
	else
	{
		OnLoaded.ExecuteIfBound(InData, nullptr);
	}
}

void UAsyncLoad::AsyncLoadList(const TArray<FSoftObjectPath>& AssetPaths, FGetListCompleteDeletgate OnLoaded, UObject* InData, int InKey)
{
	FStreamableManager& Streamable = UAssetManager::Get().GetStreamableManager();
	Streamable.RequestAsyncLoad(AssetPaths, [AssetPaths,OnLoaded,InData,InKey]()
	{
		OnLoaded.ExecuteIfBound(InData, InKey, AssetPaths);
	});
}

void UAsyncLoad::CopyTextureToPlaceholder(UTexture2D* Src, UTexture2D* Dst, int32 Size)
{
	if (!Src || !Dst || Src->GetPixelFormat() != Dst->GetPixelFormat()) return;
	int32 Width = Src->GetSizeX();
	int32 Height = Src->GetSizeY();
	if (Width != Dst->GetSizeX() || Height != Dst->GetSizeY()) return;

	FTexture2DMipMap& SrcMip = Src->GetPlatformData()->Mips[0];
	const void* SrcData = SrcMip.BulkData.LockReadOnly();

	size_t DataSize = Width * Height * Size;

	// 拷贝到独立内存
	uint8* CopyData = (uint8*)FMemory::Malloc(DataSize);
	FMemory::Memcpy(CopyData, SrcData, DataSize);
	SrcMip.BulkData.Unlock();

	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Width, Height);

	Dst->UpdateTextureRegions(
		0,
		1,
		Region,
		Width * Size,
		Size,
		CopyData,
		[](uint8* SrcData, const FUpdateTextureRegion2D* Region)
		{
			FMemory::Free(SrcData);
			delete Region;
		}
	);
}

UTexture2D* UAsyncLoad::LoadAsyncTexture(const TSoftObjectPtr<UTexture2D>& TextureSoft, int32 PlaceholderWidth, int32 PlaceholderHeight, uint8 DefaultColor, EPixelFormat Format, bool SRGB)
{
	// 1. 创建占位纹理
	UTexture2D* Placeholder = UTexture2D::CreateTransient(PlaceholderWidth, PlaceholderHeight, Format);
	Placeholder->SRGB = SRGB;
	int32 BytesPerPixel = GPixelFormats[Format].BlockBytes;
	// 填充为黑色
	{
		FTexture2DMipMap& Mip = Placeholder->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memset(Data, DefaultColor, PlaceholderWidth * PlaceholderHeight * BytesPerPixel);
		Mip.BulkData.Unlock();
		Placeholder->UpdateResource();
	}

	TWeakObjectPtr<UTexture2D> WeakPlaceholder(Placeholder);
	// 2. 异步加载真实纹理
	FStreamableManager& Streamable = UAssetManager::GetStreamableManager();
	Streamable.RequestAsyncLoad(TextureSoft.ToSoftObjectPath(),
	                            FStreamableDelegate::CreateLambda([WeakPlaceholder, TextureSoft,BytesPerPixel]()
	                            {
		                            UTexture2D* Loaded = TextureSoft.Get();
		                            if (Loaded && WeakPlaceholder.IsValid())
		                            {
			                            if (UTexture2D* PlaceholderTex = WeakPlaceholder.Get())
			                            {
				                            CopyTextureToPlaceholder(Loaded, PlaceholderTex, BytesPerPixel);
			                            }
		                            }
	                            })
	);

	return Placeholder;
}
