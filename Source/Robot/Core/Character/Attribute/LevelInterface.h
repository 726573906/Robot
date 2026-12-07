
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/IdCount.h"
#include "UObject/Interface.h"
#include "LevelInterface.generated.h"

UINTERFACE()
class ULevelInterface : public UInterface
{
	GENERATED_BODY()
};

class ROBOT_API ILevelInterface
{
	GENERATED_BODY()

public:
	/** 返回当前等级对象使用的音效配置键。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	FString GetSFXKey() const;

	virtual FString GetSFXKey_Implementation() const
	{
		return TEXT("");
	}

	/** 重置当前音效播放状态。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void ResetSFX();
	/** 返回当前等级。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	int32 GetLevel();
	/** 设置等级；bInit 表示初始化而非玩家升级。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	void SetLevel(int32 Level, bool bInit = false);
	/** 返回下一可升级等级。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	int32 GetNextLevel();
	/** 当前等级对象是否已经激活。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	bool IsActivated();
	/** 当前是否达到配置最大等级。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	bool IsMax();
	/** 返回升到下一等级需要的物品清单。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
	TArray<FIdCount> GetNeedItems();
};
