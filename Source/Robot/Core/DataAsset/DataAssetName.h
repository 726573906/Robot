
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "DataAssetName.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UDataAssetName : public UObject
{
	GENERATED_BODY()

public:
	static FName GetRobotAssetType()
	{
		return FName("BaseConfigDataAsset");
	}
};

#define CONFIG_DATA_ASSET(ClassName,ConfigType,ConfigName)\
U##ConfigType* ClassName::Get##ConfigType()\
{\
UDataAssetSubsystem* DataAssetSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UDataAssetSubsystem>();\
check(DataAssetSubsystem);\
U##ConfigType* DataAsset;\
if (DataAssetSubsystem->GetConfigDataAsset<U##ConfigType>(ConfigName, DataAsset))\
{\
return DataAsset;\
}\
return nullptr;\
}
