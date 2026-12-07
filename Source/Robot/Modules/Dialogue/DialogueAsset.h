#pragma once

#include "CoreMinimal.h"
#include "RobotDialogueTypes.h"
#include "Engine/DataAsset.h"
#include "DialogueAsset.generated.h"

/** 单个完整对话的数据资产。 */
UCLASS(BlueprintType)
class ROBOT_API UDialogueAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	FName DialogueId;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	FName GroupId;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	int32 Priority = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue", meta=(ClampMin="0.0001"))
	float SelectionWeight = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	bool bShouldSave = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	bool bRepeatable = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	FDialogueConditionSet TriggerConditions;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	FName EntryNodeId;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dialogue")
	TArray<FDialogueNodeDefinition> Nodes;

	virtual FPrimaryAssetId GetPrimaryAssetId() const override;
	const FDialogueNodeDefinition* FindNode(FName NodeId) const;
	bool ValidateConfiguration(FString& OutError) const;
};

