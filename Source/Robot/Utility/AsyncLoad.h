
#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetManager.h"
#include "UObject/Object.h"
#include "AsyncLoad.generated.h"

DECLARE_DYNAMIC_DELEGATE_TwoParams(FGetAssetDelegate, UObject*, InData, UObject*, Asset);

DECLARE_DYNAMIC_DELEGATE_TwoParams(FGetClassDelegate, UObject*, InData, UClass*, Class);

DECLARE_DYNAMIC_DELEGATE_ThreeParams(FGetListCompleteDeletgate, UObject*, InData, const int32, Key, const TArray<FSoftObjectPath>&, AssetPaths);

UCLASS()
class ROBOT_API UAsyncLoad : public UObject
{
	GENERATED_BODY()
	/** 执行 AsyncLoadAsset。 */
	UFUNCTION(BlueprintCallable, Category = "AsyncLoad")
	static void AsyncLoadAsset(const FSoftObjectPath& AssetPath, FGetAssetDelegate OnLoaded, UObject* InData = nullptr);

	/** 执行 AsyncLoadClass。 */
	UFUNCTION(BlueprintCallable, Category = "AsyncLoad")
	static void AsyncLoadClass(const FSoftClassPath& ClassPath, FGetClassDelegate OnLoaded, UObject* InData = nullptr);

	/** 执行 AsyncLoadList。 */
	UFUNCTION(BlueprintCallable, Category = "AsyncLoad")
	static void AsyncLoadList(const TArray<FSoftObjectPath>& AssetPaths, FGetListCompleteDeletgate OnLoaded, UObject* InData = nullptr, int InKey = 0);

public:
	template <typename T>
	static void AsyncLoadAsset(const FSoftObjectPath& AssetPath, TFunction<void(T*)> OnLoaded)
	{
		if (AssetPath.IsValid())
		{
			if (auto Object = AssetPath.ResolveObject())
			{
				OnLoaded(Cast<T>(Object));
			}
			else
			{
				FStreamableManager& Streamer = UAssetManager::GetStreamableManager();
				auto Handle = Streamer.RequestAsyncLoad(AssetPath, [AssetPath,OnLoaded]()
				{
					OnLoaded(Cast<T>(AssetPath.ResolveObject()));
				});
			}
		}
		else
		{
			OnLoaded(nullptr);
		}
	}

	static void AsyncLoadClass(const FSoftClassPath& ClassPath, TFunction<void(UClass*)> OnLoaded);

	/** 创建并返回一个占位纹理，同时开始异步加载真正的纹理 */
	UFUNCTION(BlueprintCallable, Category = "AsyncLoad")
	static UTexture2D* LoadAsyncTexture(const TSoftObjectPtr<UTexture2D>& TextureSoft, int32 PlaceholderWidth, int32 PlaceholderHeight, uint8 DefaultColor = 0, EPixelFormat Format = PF_R8G8B8A8, bool SRGB = true);
	static void CopyTextureToPlaceholder(UTexture2D* Src, UTexture2D* Dst, int32 Size);
};
