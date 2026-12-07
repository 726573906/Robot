#pragma once

#include "CoreMinimal.h"
#include "CommonSessionSubsystem.h"
#include "Robot/Modules/World/Data/RobotWorldInfo.h"
#include "RobotWorldInfoItem.generated.h"

/** 蓝图世界列表项；只有在线项才持有可加入的搜索结果。 */
UCLASS(BlueprintType)
class ROBOT_API URobotWorldInfoItem : public UObject
{
	GENERATED_BODY()

public:
	/** 当前列表项展示的世界注册信息和在线状态。 */
	UPROPERTY(BlueprintReadOnly, Category="World")
	FRobotWorldInfo WorldInfo;

	/** 在线列表项对应的原始搜索结果；离线注册世界始终为空。 */
	UPROPERTY(Transient)
	TObjectPtr<UCommonSession_SearchResult> SearchResult;
};
