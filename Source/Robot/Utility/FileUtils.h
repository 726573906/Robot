
#pragma once

#include "CoreMinimal.h"
#include "Engine/Texture.h"
#include "IImageWrapper.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "PixelFormat.h"

#include "FileUtils.generated.h"


USTRUCT(BlueprintType)
struct FLocalImageFileData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	UTexture2DDynamic* Texture = nullptr;

	UPROPERTY(BlueprintReadOnly)
	FString Base64Data;
};

/**
 *
 */
UCLASS()
class ROBOT_API UFileUtils : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	static FString GetUserDataSaveDir();
	static FString GetAbsoluteSaveDir();
	/** 执行 ReadDirs。 */
	UFUNCTION(BlueprintCallable)
	static void ReadDirs(const FString& DirPath, TArray<FString>& OutFiles, const FString& FileExtension = "");

	/** 执行 FileExists。 */
	UFUNCTION(BlueprintPure)
	static bool FileExists(const FString& FilePath);

	/** 查询或计算 GetFileSize。 */
	UFUNCTION(BlueprintCallable)
	static int64 GetFileSize(const FString& FilePath);

	/** 执行 LoadFile。 */
	UFUNCTION(BlueprintCallable)
	static bool LoadFile(const FString& FilePath, TArray<uint8>& Bytes);

	static bool CopyFile(const FString& toPath, const FString& fromPath);

	/** 执行 SaveFile。 */
	UFUNCTION(BlueprintCallable)
	static bool SaveFile(const FString& FilePath, const TArray<uint8>& Bytes);

	/** 执行 SaveStringToFile。 */
	UFUNCTION(BlueprintCallable)
	static bool SaveStringToFile(const FString& FilePath, const FString& Content);

	static void LoadFileAsync(const FString& FilePath, TFunction<void(const TArray<uint8>& Bytes, bool IsSuccess)> OnComplete);
	static void LoadFileAsync(const FString& FilePath, TFunction<void(const FString& Content, bool IsSuccess)> OnComplete);

	static void SaveFileAsync(const FString& FilePath, const TArray<uint8>& Bytes, TFunction<void(bool IsSuccess)> OnComplete = nullptr);

	static bool ResizeImage(const TSharedPtr<IImageWrapper>& Wrapper, int32 NewWidth, int32 NewHeight, TSharedPtr<IImageWrapper> NewWrapper = nullptr);


	static UTexture2D* CreateTexture2d(const void* PixelData, int32 DataSize, int32 SizeX, int32 SizeY, EPixelFormat InFormat = PF_B8G8R8A8);

	static UTexture2D* CreateTexture2dFromImageWrapper(const TSharedPtr<IImageWrapper>& ImageWrapper);

	/** 执行 CreateDynamicTexture2d。 */
	UFUNCTION(BlueprintCallable)
	static UTexture2DDynamic* CreateDynamicTexture2d(TArray<uint8> PixelData, int32 SizeX, int32 SizeY, bool bSRGB);

	/** 执行 CreateDynamicTexture2dWithCompressedData。 */
	UFUNCTION(BlueprintCallable)
	static UTexture2DDynamic* CreateDynamicTexture2dWithCompressedData(const TArray<uint8>& Bytes);

	/** 执行 CreateTexture2dWithCompressedData。 */
	UFUNCTION(BlueprintCallable)
	static UTexture2D* CreateTexture2dWithCompressedData(const TArray<uint8>& Bytes);

	static UTexture2DDynamic* CreateDynamicTexture2dFromImageWrapper(const TSharedPtr<IImageWrapper>& ImageWrapper);

	static EImageFormat GetImageFormat(const FString& FilePath);

	static const inline uint8 IMAGE_MAGIC_GIF87[] = {'G', 'I', 'F', '8', '7', 'a'};
	static const inline uint8 IMAGE_MAGIC_GIF89[] = {'G', 'I', 'F', '8', '9', 'a'};

	static bool IsGif(const TArray<uint8>& Data);

	template <int32 MagicCount>
	static bool StartsWith(const TArray<uint8>& Content, const uint8 (&Magic)[MagicCount])
	{
		return StartsWith(Content.GetData(), Content.Num(), Magic);
	}

	template <int32 MagicCount>
	static bool StartsWith(const uint8* Content, int64 ContentSize, const uint8 (&Magic)[MagicCount])
	{
		if (ContentSize < MagicCount)
		{
			return false;
		}

		for (int32 I = 0; I < MagicCount; ++I)
		{
			if (Content[I] != Magic[I])
			{
				return false;
			}
		}

		return true;
	}

	static EImageFormat GetImageFormat(const TArray<uint8>& Data);

	static EImageFormat GetImageFormatFromExtension(const FString& Extension);

	static TSharedPtr<IImageWrapper> CreateImageWrapper(const EImageFormat& Format);
	static TSharedPtr<IImageWrapper> CreateImageWrapper(const FString& FilePath);
	static TSharedPtr<IImageWrapper> CreateImageWrapper(const TArray<uint8>& Data);

	static FString GetImageExtension(const FString& FilePath);

	static FString GetImageExtension(const TArray<uint8>& Data);

	static FString GetImageExtension(const EImageFormat& Format);

	/** 查询或计算 GetTextureSize。 */
	UFUNCTION(BlueprintCallable)
	static void GetTextureSize(UTexture* Texture, int32& Width, int32& Height)
	{
		if (Texture->IsValidLowLevel())
		{
			Width = Texture->GetSurfaceWidth();
			Height = Texture->GetSurfaceHeight();
		}
		else
		{
			Width = 0;
			Height = 0;
		}
	}

	static bool GetRenderTargetRawImageData(UTextureRenderTarget2D* RenderTarget, TArray<FColor>& OutImageData);

	/** 查询或计算 GetRenderTargetToCompressedData。 */
	UFUNCTION(BlueprintCallable)
	static bool GetRenderTargetToCompressedData(UTextureRenderTarget2D* RenderTarget, TArray<uint8>& OutData, const FString& Type = "png", bool SRGB = true);

	/**
	 * 读取指定长度的文件
	 * @param FilePath 
	 * @param Bytes 
	 * @param Length 
	 * @return 
	 */
	UFUNCTION(BlueprintCallable)
	static bool LoadFileWithLength(const FString& FilePath, TArray<uint8>& Bytes, int32 Length);


	/** 执行 LoadFileToBase64String。 */
	UFUNCTION(BlueprintCallable)
	static bool LoadFileToBase64String(const FString& FilePath, FString& FileBase64String);

	/** 执行 LoadImageByPath。 */
	UFUNCTION(BlueprintCallable)
	static bool LoadImageByPath(const FString& FilePath, FLocalImageFileData& Data, bool GetBase64String = false,
	                      int32 LimitSize = 1024);

	/** 执行 Md5File。 */
	UFUNCTION(BlueprintCallable, DisplayName = "MD5 File")
	static FString Md5File(const FString& FilePath);

	/**
	* 根据资源名读取本地完整gif路径
	* 资源路径固定
	* @param FileName 资源名
	* @param GifFilePath 本地完整路径
	* 
	*/
	UFUNCTION(BlueprintCallable, DisplayName = "Get GifPath By FileName")
	static bool GetPackageGifPath(const FString& FileName, FString& GifFilePath);

	/**
	* 检测Gif路径
	* @param FilePath gif类型拼接完整路径
	* @param outPath 
	*/
	UFUNCTION(BlueprintCallable, DisplayName = "CheckGifPath")
	static bool CheckGifRelativePath(const FString& FilePath, FString& OutPath);
};
