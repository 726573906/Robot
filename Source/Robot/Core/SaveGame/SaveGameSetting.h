
#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "SaveGameSetting.generated.h"

/**
 * 
 */
UCLASS(config = Env, defaultconfig, DisplayName = "UGCResource")
class ROBOT_API USaveGameSetting : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** 查询或计算 Get。 */
	UFUNCTION(BlueprintCallable, BlueprintPure)
	static USaveGameSetting* Get() { return GetMutableDefault<USaveGameSetting>(); }

	static FString GetAbsoluteSaveDir();
	static bool GetFreeSpace(const FString& Path, int64& OutFreeBytes, int64& OutTotalBytes);

	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = BaseConfig)
	TArray<FName> CloudNames = {NAME_None, FName("Steam"), FName("EOS")};
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = BaseConfig, meta = (GetOptions = "GetCloudKeyList"))
	FName CloudName = NAME_None;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = BaseConfig, meta=(ClampMin="0", ClampMax="10"))
	int32 CloudWriteRetryCount = 3;
	UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = BaseConfig, meta=(ClampMin="5.0", ClampMax="300.0"))
	float CloudOperationTimeoutSeconds = 20.0f;
	UFUNCTION()
	TArray<FName> GetCloudKeyList() const
	{
		return CloudNames;
	}
};
