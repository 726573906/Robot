#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "ContainerConfig.generated.h"

USTRUCT(BlueprintType)
struct ROBOT_API FContainerTemplateConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FName ItemType;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 MinItems = 1;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 MaxItems = 5;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="0"))
	int32 LootRareValue = 5;

	bool IsValid(FString* OutError = nullptr) const;
};

USTRUCT(BlueprintType)
struct ROBOT_API FDungeonConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	TArray<FString> ContainerIds;

	bool IsValid(FString* OutError = nullptr) const;
};

USTRUCT(BlueprintType)
struct ROBOT_API FDungeonContainerConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString DungeonId;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString TemplateId;
	/** 1-10 scale: 10 means 100%, 1 means 10%. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, meta=(ClampMin="1", ClampMax="10"))
	int32 RefreshProbability = 10;

	bool IsValid(FString* OutError = nullptr) const;
};

USTRUCT(BlueprintType)
struct ROBOT_API FDungeonRefreshTriggerConfig : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString Id;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite)
	FString DungeonId;

	bool IsValid(FString* OutError = nullptr) const;
};
