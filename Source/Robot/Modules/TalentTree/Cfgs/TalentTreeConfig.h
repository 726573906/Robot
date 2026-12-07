
#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "UObject/SoftObjectPath.h"
#include "TalentTreeConfig.generated.h"

struct FIdCount;

/** 天赋树每个节点、每个等级的一行配置。DataTable RowName 必须与 Key 相同。 */
USTRUCT(BlueprintType)
struct ROBOT_API FTalentTreeConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree")
	FString Key;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree")
	FGameplayTag Node;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree", meta=(ClampMin="0"))
	int32 Level = 0;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree")
	TArray<FString> UnlockId;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree")
	FText Name;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree")
	FSoftObjectPath Icon;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree")
	FText Des;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree|Cost")
	FString NeedItem;

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree|Death",
		meta=(ClampMin="0.0", ClampMax="1.0"))
	float TalentItemDropProbability = 0.0f;

	/** 本等级提供的功能类型；每个节点的各等级应使用同一类型。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree|Function",
		meta=(Categories="TalentTree.Function"))
	FGameplayTag FunctionType;

	/** 本等级新增值；运行时会从 0 级累计到当前等级。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree|Function", meta=(ClampMin="0.0"))
	float LevelValue = 0.0f;

	/** BaseAttribute 功能的目标 XAttrKey；其他功能保持为空。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="TalentTree|Function",
		meta=(Categories="XAttrKey", EditCondition="FunctionType == 'TalentTree.Function.BaseAttribute'"))
	FGameplayTag TargetAttribute;

	bool ParseNeedItems(TArray<FIdCount>& OutItems) const;
};

