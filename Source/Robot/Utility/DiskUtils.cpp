// Fill out your copyright notice in the Description page of Project Settings.


#include "DiskUtils.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"   // 已处理宏冲突

bool UDiskUtils::GetFreeSpace(const FString& Path, int64& OutFreeBytes, int64& OutTotalBytes)
{
	ULARGE_INTEGER FreeBytesAvailable, TotalNumberOfBytes, TotalNumberOfFreeBytes;
	bool bSuccess = false;
	if (GetDiskFreeSpaceExW(*Path, &FreeBytesAvailable, &TotalNumberOfBytes, &TotalNumberOfFreeBytes))
	{
		OutFreeBytes = FreeBytesAvailable.QuadPart;
		OutTotalBytes = TotalNumberOfBytes.QuadPart;
		bSuccess = true;
	}
	return bSuccess;
}
#endif
