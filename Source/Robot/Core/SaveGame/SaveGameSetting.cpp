// Fill out your copyright notice in the Description page of Project Settings.


#include "SaveGameSetting.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"

FString USaveGameSetting::GetAbsoluteSaveDir()
{
	static FString CurrentSaveDir = "";
	if (!CurrentSaveDir.IsEmpty())
	{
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
		if (GetFreeSpace(Disk, FreeSpace, TotalSpace))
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

bool USaveGameSetting::GetFreeSpace(const FString& Path, int64& OutFreeBytes, int64& OutTotalBytes)
{
#if PLATFORM_WINDOWS
	ULARGE_INTEGER FreeBytesAvailable, TotalNumberOfBytes, TotalNumberOfFreeBytes;

	if (GetDiskFreeSpaceExW(*Path, &FreeBytesAvailable, &TotalNumberOfBytes, &TotalNumberOfFreeBytes))
	{
		OutFreeBytes = FreeBytesAvailable.QuadPart;
		OutTotalBytes = TotalNumberOfBytes.QuadPart;
		return true;
	}
#endif
	return false;
}
