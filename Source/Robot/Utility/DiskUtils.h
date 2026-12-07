
#pragma once

#include "CoreMinimal.h"

#include "DiskUtils.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UDiskUtils : public UObject
{
	GENERATED_BODY()

public:
	/** 查询或计算 GetFreeSpace。 */
	UFUNCTION(BlueprintCallable)
	static bool GetFreeSpace(const FString& Path, int64& OutFreeBytes, int64& OutTotalBytes);
};
