
#pragma once

#include "CoreMinimal.h"

#include "SkillCoreConfig.generated.h"

USTRUCT(BlueprintType)
struct FSkillCoreConfig : public FTableRowBase
{
	GENERATED_BODY()
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Level = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText Name;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FText Desc;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Icon;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString GE;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Temperature = 0;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	int32 Energy = 0;
};
