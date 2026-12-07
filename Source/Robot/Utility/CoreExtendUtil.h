
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Robot/Modules/Items/Data/IdCount.h"
#include "CoreExtendUtil.generated.h"

/**
 * 
 */
UCLASS()
class ROBOT_API UCoreExtendUtil : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	inline const static FString ActorHyphen = "_*_";
	/** 设置 SetActorTag。 */
	UFUNCTION(BlueprintCallable)
	static void SetActorTag(AActor* Actor, FString TagKey, FString TagValue);
	/** 把 A:1|B:2|C:3 解析成物品 ID 与数量数组。 */
	UFUNCTION(BlueprintCallable)
	static TArray<FIdCount> ParseIdCountFromString(FString String, const int32 DefaultCount = 0);
	/** 把竖线分隔文本解析成字符串数组。 */
	UFUNCTION(BlueprintCallable)
	static TArray<FString> ParseStringArrayFromString(FString String);
	/** 把若干 ItemId:Count 文本解析成物品 ID 与数量数组。 */
	UFUNCTION(BlueprintCallable)
	static TArray<FIdCount> ParseIdCountFromStringArray(TArray<FString> StringArray, const int32 DefaultCount = 0);
};
