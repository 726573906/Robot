// Fill out your copyright notice in the Description page of Project Settings.


#include "FileUtils.h"

#include "Async/Async.h"
#include "DiskUtils.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "IImageWrapperModule.h"
#include "ImageUtils.h"
#include "Engine/Texture2DDynamic.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "TextureResource.h"

IImageWrapperModule& GetImageWrapperModule()
{
	return FModuleManager::LoadModuleChecked<IImageWrapperModule>(FName("ImageWrapper"));
}

EPixelFormat GetPixelFormatFromImageWrapper(const TSharedPtr<IImageWrapper>& ImageWrapper)
{
	const auto Format = ImageWrapper->GetClosestRawImageFormat();
	EPixelFormat PixelFormat;
	switch (Format)
	{
	case ERawImageFormat::Type::G8:
		PixelFormat = PF_G8;
		break;
	case ERawImageFormat::Type::BGRA8:
		PixelFormat = PF_B8G8R8A8;
		break;
	case ERawImageFormat::Type::RGBA16:
		PixelFormat = PF_R16G16B16A16_UINT;
		break;
	default:
		PixelFormat = PF_Unknown;
		break;
	}
	return PixelFormat;
}

FString UFileUtils::GetUserDataSaveDir()
{
	return FPaths::Combine(GetAbsoluteSaveDir(), "UserData");
}

FString UFileUtils::GetAbsoluteSaveDir()
{
	static FString CurrentSaveDir = "";
	if (!CurrentSaveDir.IsEmpty())
	{
		return CurrentSaveDir;
	}

	// 专服可把该目录指向持久卷，例如：-ServerSaveDir=D:/RobotServerData。
	FString ConfiguredServerSaveDir;
	if (FParse::Value(FCommandLine::Get(), TEXT("ServerSaveDir="), ConfiguredServerSaveDir))
	{
		ConfiguredServerSaveDir = ConfiguredServerSaveDir.TrimStartAndEnd();
		if (!ConfiguredServerSaveDir.IsEmpty())
		{
			CurrentSaveDir = FPaths::ConvertRelativePathToFull(ConfiguredServerSaveDir);
			FPaths::NormalizeDirectoryName(CurrentSaveDir);
			UE_LOG(LogTemp, Log, TEXT("使用显式服务端持久化目录：%s"), *CurrentSaveDir);
			return CurrentSaveDir;
		}
	}
	if (IsRunningDedicatedServer())
	{
		// 不再沿用开发环境的“选择剩余空间最大磁盘”逻辑，保证同一实例重启后路径可预测。
		CurrentSaveDir = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ServerData")));
		FPaths::NormalizeDirectoryName(CurrentSaveDir);
		UE_LOG(LogTemp, Warning,
			TEXT("专服未配置 -ServerSaveDir；暂用 %s。生产环境应将 -ServerSaveDir 指向持久卷。"),
			*CurrentSaveDir);
		return CurrentSaveDir;
	}

#if !UE_BUILD_SHIPPING && PLATFORM_WINDOWS//非正式版本并且是Windows版本，使用固定保存路径，方便内部测试时缓存
	//先从 H盘遍历到D盘
	static TArray<FString> Disks = {"I:", "H:", "G:", "F:", "E:", "D:"};
	static FString Dir = "Robot_Develop_Save_Path";
	for (auto& Disk : Disks)
	{
		auto SaveDir = FPaths::Combine(Disk, Dir);
		if (FPlatformFileManager::Get().GetPlatformFile().DirectoryExists(*SaveDir))
		{
			CurrentSaveDir = SaveDir;
			return CurrentSaveDir;
		}
	}

	FString MaxFreeSpaceDisk = "D:";
	int64 MaxFreeSpace = 0;
	for (auto& Disk : Disks)
	{
		//还未创建过文件夹
		int64 FreeSpace, TotalSpace;
		if (UDiskUtils::GetFreeSpace(Disk, FreeSpace, TotalSpace))
		{
			if (FreeSpace > MaxFreeSpace)
			{
				MaxFreeSpace = FreeSpace;
				MaxFreeSpaceDisk = Disk;
			}
		}
	}
	CurrentSaveDir = FPaths::Combine(MaxFreeSpaceDisk, Dir);
	return CurrentSaveDir;

#else //正式版本，用项目的保存目录
	CurrentSaveDir = FPaths::ProjectSavedDir();
	if (FPaths::IsRelative(CurrentSaveDir))
	{
		CurrentSaveDir = FPaths::ConvertRelativePathToFull(CurrentSaveDir);
	}
	return CurrentSaveDir;

#endif
}

void UFileUtils::ReadDirs(const FString& DirPath, TArray<FString>& OutFiles, const FString& FileExtension)
{
	// 获取指定目录下的文件路径
	IFileManager& FileManager = IFileManager::Get();

	// 使用 FileManager 获取目录下的所有文件
	FileManager.FindFiles(OutFiles, *DirPath, *FileExtension);
}

bool UFileUtils::FileExists(const FString& FilePath)
{
	auto& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	return PlatformFile.FileExists(*FilePath);
}

int64 UFileUtils::GetFileSize(const FString& FilePath)
{
	auto& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	return PlatformFile.FileSize(*FilePath);
}

bool UFileUtils::LoadFile(const FString& FilePath, TArray<uint8>& Bytes)
{
	const auto flag = FileExists(*FilePath);
	if (flag)
	{
		return FFileHelper::LoadFileToArray(Bytes, *FilePath);
	}
	return flag;
}

bool UFileUtils::CopyFile(const FString& toPath, const FString& fromPath)
{
	const auto flag = FileExists(*fromPath);
	if (flag)
	{
		auto& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		PlatformFile.CopyFile(*toPath, *fromPath);
	}
	return flag;
}

bool UFileUtils::SaveFile(const FString& FilePath, const TArray<uint8>& Bytes)
{
	return FFileHelper::SaveArrayToFile(Bytes, *FilePath);
}

bool UFileUtils::SaveStringToFile(const FString& FilePath, const FString& Content)
{
	return FFileHelper::SaveStringToFile(Content, *FilePath);
}

void UFileUtils::LoadFileAsync(const FString& FilePath, TFunction<void(const TArray<uint8>& Bytes, bool IsSuccess)> OnComplete)
{
	checkf(OnComplete, TEXT("OnComplete函数不能为空"));
	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [FilePath,OnComplete]()
	{
		TArray<uint8> Bytes;
		bool Flag = FFileHelper::LoadFileToArray(Bytes, *FilePath);
		if (OnComplete)
		{
			OnComplete(Bytes, Flag);
		}
	});
}

void UFileUtils::LoadFileAsync(const FString& FilePath, TFunction<void(const FString& Content, bool IsSuccess)> OnComplete)
{
	checkf(OnComplete, TEXT("OnComplete函数不能为空"));
	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [FilePath,OnComplete]()
	{
		FString Content;
		bool Flag = FFileHelper::LoadFileToString(Content, *FilePath);
		if (OnComplete)
		{
			OnComplete(Content, Flag);
		}
	});
}

void UFileUtils::SaveFileAsync(const FString& FilePath, const TArray<uint8>& Bytes, TFunction<void(bool IsSuccess)> OnComplete)
{
	if (Bytes.IsEmpty())
	{
		OnComplete(true);
		return;
	}

	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, [Bytes,FilePath,OnComplete]()
	{
		bool Flag = false;
		if (!Bytes.IsEmpty()) //原本有数据的，现在没数据了，认为存储失败
		{
			Flag = FFileHelper::SaveArrayToFile(Bytes, *FilePath);
		}
		if (OnComplete)
		{
			OnComplete(Flag);
		}
	});
}


bool UFileUtils::ResizeImage(const TSharedPtr<IImageWrapper>& Wrapper, int32 NewWidth, int32 NewHeight, TSharedPtr<IImageWrapper> NewWrapper)
{
	// FImage Image;
	// if (Wrapper->GetRawImage(Image))
	// {
	// 	FImage NewImage;
	// 	Image.ResizeTo(NewImage, NewWidth, NewHeight, Image.Format, Image.GetGammaSpace());
	//
	// 	if (!NewWrapper)
	// 	{
	// 		NewWrapper = Wrapper;
	// 	}
	// 	return NewWrapper->SetRaw(NewImage.RawData.GetData(), NewImage.RawData.Num(), NewWidth, NewHeight, Wrapper->GetFormat(), Wrapper->GetBitDepth());
	// }
	// UE_LOG(LogTemp, Error, TEXT("传入的ImageWrapper无法解析数据"));
	return false;
}

UTexture2D* UFileUtils::CreateTexture2d(const void* PixelData, int32 DataSize, int32 Width, int32 Height, EPixelFormat InFormat)
{
	if (DataSize > 0)
	{
		UTexture2D* NewTexture = UTexture2D::CreateTransient(Width, Height, InFormat);
		if (InFormat == PF_G8)
		{
			NewTexture->SRGB = 0;
			NewTexture->CompressionSettings = TC_Grayscale;
		}
		void* TextureData = NewTexture->GetPlatformData()->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(TextureData, PixelData, DataSize);
		NewTexture->GetPlatformData()->Mips[0].BulkData.Unlock();
		NewTexture->NeverStream = false;
		NewTexture->GetPlatformData()->SetNumSlices(1);
		NewTexture->UpdateResource();

		NewTexture->ClearFlags(RF_Transient | RF_Standalone);
		return NewTexture;
	}
	return nullptr;
}

UTexture2D* UFileUtils::CreateTexture2dFromImageWrapper(const TSharedPtr<IImageWrapper>& ImageWrapper)
{
	TArray64<uint8> RawData;
	if (ImageWrapper->GetRaw(ImageWrapper->GetFormat(), ImageWrapper->GetBitDepth(), RawData))
	{
		return CreateTexture2d(RawData.GetData(), RawData.Num(), ImageWrapper->GetWidth(), ImageWrapper->GetHeight(), GetPixelFormatFromImageWrapper(ImageWrapper));
	}
	return nullptr;
}

UTexture2DDynamic* UFileUtils::CreateDynamicTexture2d(TArray<uint8> RawData, int32 Width, int32 Height, bool bSRGB)
{
#if UE_SERVER
	// Dedicated Server 没有渲染资源，FTexture2DDynamicResource 的写入接口也不会参与编译。
	return nullptr;
#else
	if (UTexture2DDynamic* TextureDynamic = UTexture2DDynamic::Create(Width, Height))
	{
		TextureDynamic->SRGB = bSRGB;
		TextureDynamic->NeverStream = false;
		TextureDynamic->UpdateResource();

		if (auto TextureResource = static_cast<FTexture2DDynamicResource*>(TextureDynamic->GetResource()))
		{
			ENQUEUE_RENDER_COMMAND(FWriteRawDataToTexture)(
				[TextureResource, RawData = MoveTemp(RawData)](FRHICommandListImmediate&)
				{
					TextureResource->WriteRawToTexture_RenderThread(RawData);
				});
		}
		return TextureDynamic;
	}
	return nullptr;
#endif
}

UTexture2DDynamic* UFileUtils::CreateDynamicTexture2dWithCompressedData(const TArray<uint8>& Bytes)
{
	if (Bytes.Num() > 0)
	{
		const auto ImageWrapper = CreateImageWrapper(Bytes);
		if (ImageWrapper.IsValid() && ImageWrapper->SetCompressed(Bytes.GetData(), Bytes.Num()))
		{
			return CreateDynamicTexture2dFromImageWrapper(ImageWrapper);
		}
	}
	return nullptr;
}

UTexture2D* UFileUtils::CreateTexture2dWithCompressedData(const TArray<uint8>& Bytes)
{
	if (Bytes.Num() > 0)
	{
		const auto ImageWrapper = CreateImageWrapper(Bytes);
		if (ImageWrapper.IsValid() && ImageWrapper->SetCompressed(Bytes.GetData(), Bytes.Num()))
		{
			return CreateTexture2dFromImageWrapper(ImageWrapper);
		}
	}
	return nullptr;
}

UTexture2DDynamic* UFileUtils::CreateDynamicTexture2dFromImageWrapper(const TSharedPtr<IImageWrapper>& ImageWrapper)
{
	TArray64<uint8> RawData;
	if (ImageWrapper->GetRaw(ERGBFormat::BGRA, 8, RawData))
	{
		return CreateDynamicTexture2d(TArray<uint8>(RawData), ImageWrapper->GetWidth(), ImageWrapper->GetHeight(), ImageWrapper->GetSRGB());
	}
	return nullptr;
}

EImageFormat UFileUtils::GetImageFormat(const FString& FilePath)
{
	TArray<uint8> Data;
	LoadFileWithLength(*FilePath, Data, 20); //只读取前20字节
	return GetImageFormat(Data);
}

bool UFileUtils::IsGif(const TArray<uint8>& Data)
{
	return StartsWith(Data, IMAGE_MAGIC_GIF87) || StartsWith(Data, IMAGE_MAGIC_GIF89);
}

EImageFormat UFileUtils::GetImageFormat(const TArray<uint8>& Data)
{
	return GetImageWrapperModule().DetectImageFormat(Data.GetData(), Data.Num());
}

EImageFormat UFileUtils::GetImageFormatFromExtension(const FString& Extension)
{
	return GetImageWrapperModule().GetImageFormatFromExtension(*Extension.ToLower());
}

TSharedPtr<IImageWrapper> UFileUtils::CreateImageWrapper(const EImageFormat& Format)
{
	return GetImageWrapperModule().CreateImageWrapper(Format);
}

TSharedPtr<IImageWrapper> UFileUtils::CreateImageWrapper(const FString& FilePath)
{
	return CreateImageWrapper(GetImageFormat(FilePath));
}

TSharedPtr<IImageWrapper> UFileUtils::CreateImageWrapper(const TArray<uint8>& Data)
{
	return CreateImageWrapper(GetImageFormat(Data));
}

FString UFileUtils::GetImageExtension(const FString& FilePath)
{
	return GetImageExtension(GetImageFormat(FilePath));
}

FString UFileUtils::GetImageExtension(const TArray<uint8>& Data)
{
	return GetImageExtension(GetImageFormat(Data));
}

FString UFileUtils::GetImageExtension(const EImageFormat& Format)
{
	if (Format == EImageFormat::Invalid)
	{
		return "";
	}
	return GetImageWrapperModule().GetExtension(Format);
}


bool UFileUtils::GetRenderTargetRawImageData(UTextureRenderTarget2D* RenderTarget, TArray<FColor>& OutImageData)
{
	if (!RenderTarget)
	{
		UE_LOG(LogTemp, Warning, TEXT("RenderTarget is null."));
		return false;
	}

	if (FTextureRenderTargetResource* RenderTargetResource = RenderTarget->GameThread_GetRenderTargetResource())
	{
		// 读取像素并存储在 OutImageData 中
		return RenderTargetResource->ReadPixels(OutImageData);
	}
	return false;
}

bool UFileUtils::GetRenderTargetToCompressedData(UTextureRenderTarget2D* RenderTarget, TArray<uint8>& OutData, const FString& Type, bool SRGB)
{
	FImage Image;
	if (FImageUtils::GetRenderTargetImage(RenderTarget, Image))
	{
		if (!SRGB)
		{
			Image.ChangeFormat(Image.Format, EGammaSpace::Linear);
		}
		const auto Wrapper = CreateImageWrapper(GetImageFormatFromExtension(Type));
		const auto& RawData = Image.RawData;
		Wrapper->SetRaw(RawData.GetData(), RawData.Num(), RenderTarget->SizeX, RenderTarget->SizeY, ERGBFormat::BGRA, 8);
		OutData = Wrapper->GetCompressed();
		return true;
	}
	return false;
}

bool UFileUtils::LoadFileWithLength(const FString& FilePath, TArray<uint8>& Result, int32 Length)
{
	int32 Flags = 0;
	const TCHAR* Filename = *FilePath;
	FScopedLoadingState ScopedLoadingState(Filename);

	FArchive* Reader = IFileManager::Get().CreateFileReader(Filename, Flags);
	if (!Reader)
	{
		if (!(Flags & FILEREAD_Silent))
		{
			UE_LOG(LogStreaming, Warning, TEXT("Failed to read file '%s' error."), Filename);
		}
		return false;
	}
	int64 TotalSize64 = Reader->TotalSize();
	if (TotalSize64 + 2 > MAX_int32)
	{
		if (!(Flags & FILEREAD_Silent))
		{
			UE_LOG(LogStreaming, Error, TEXT("File '%s' is too large for 32-bit reader (%lld), use TArray64."),
			       Filename, TotalSize64);
		}
		return false;
	}
	int32 TotalSize = (int32)TotalSize64;
	TotalSize = TotalSize < Length ? TotalSize : Length;
	// Allocate slightly larger than file size to avoid re-allocation when caller null terminates file buffer
	Result.Reset(TotalSize + 2);
	Result.AddUninitialized(TotalSize);
	Reader->Serialize(Result.GetData(), Result.Num());
	bool Success = Reader->Close();
	delete Reader;
	return Success;
}

bool UFileUtils::LoadFileToBase64String(const FString& FilePath, FString& FileBase64String)
{
	TArray<uint8> Bytes;
	const auto flag = LoadFile(FilePath, Bytes);
	if (flag)
	{
		FileBase64String = *FBase64::Encode(TArray<uint8>(Bytes.GetData(), Bytes.Num()));
	}
	return flag;
}

bool UFileUtils::LoadImageByPath(const FString& FilePath, FLocalImageFileData& Data, bool GetBase64String, int32 LimitSize)
{
	TArray<uint8> Bytes;
	auto flag = LoadFile(FilePath, Bytes);
	if (flag)
	{
		if (TSharedPtr<IImageWrapper> ImageWrapper = CreateImageWrapper(Bytes))
		{
			ImageWrapper->SetCompressed(Bytes.GetData(), Bytes.Num());
			const auto Width = ImageWrapper->GetWidth();
			const auto Height = ImageWrapper->GetHeight();
			if (Width > LimitSize || Height > LimitSize)
			{
				return false;
			}

			Data.Texture = CreateDynamicTexture2dFromImageWrapper(ImageWrapper);
		}

		if (GetBase64String)
		{
			Data.Base64Data = *FBase64::Encode(TArray<uint8>(Bytes.GetData(), Bytes.Num()));
		}
	}
	return flag;
}

FString UFileUtils::Md5File(const FString& FilePath)
{
	if (FileExists(*FilePath))
	{
		TArray<uint8> Bytes;
		FFileHelper::LoadFileToArray(Bytes, *FilePath);
		return FMD5::HashBytes(Bytes.GetData(), Bytes.Num());
	}
	return "";
}

bool UFileUtils::GetPackageGifPath(const FString& FileName, FString& GifFilePath)
{
	FString Fullpath = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Gifs"), FileName);
	FString SearchName = FPaths::GetCleanFilename(Fullpath) + TEXT("*.gif");

	TArray<FString> GifFiles;
	IFileManager::Get().FindFilesRecursive(GifFiles, *FPaths::GetPath(Fullpath), *SearchName, true, false, false);
	if (GifFiles.Num() > 0)
	{
		GifFilePath = GifFiles[0];
		return true;
	}
	return false;
}

bool UFileUtils::CheckGifRelativePath(const FString& FilePath, FString& OutPath)
{
	OutPath = FilePath;
	if (FPaths::GetExtension(FilePath).Equals(TEXT("gif")))
	{
		FString left, right;
		FilePath.Split(TEXT("Game/"), &left, &right);
		OutPath = FPaths::Combine(FPaths::ProjectContentDir(), right);
		return true;
	}
	return false;
}
