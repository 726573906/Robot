
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Task/TaskState.h"
#include "Robot/Modules/Task/Cfgs/TaskParserConfig.h"
#include "UObject/Object.h"
#include "BaseTaskParser.generated.h"

/**
 * 
 */
UCLASS(Blueprintable)
class ROBOT_API UBaseTaskParser : public UObject
{
	GENERATED_BODY()

protected:
	UPROPERTY(Transient)
	FString TaskId;
	UPROPERTY(Transient)
	FText TaskDesc;
	UPROPERTY(Transient)
	FText TaskName;
	UPROPERTY(Transient)
	FString Data1;
	UPROPERTY(Transient)
	FString Data2;
	UPROPERTY(Transient)
	FString Data3;
	UPROPERTY(Transient)
	int32 Total = 0;
	UPROPERTY(Transient)
	int32 Progress = 0;
	UPROPERTY(Transient)
	ETaskState State = ETaskState::UnTaken;

public:
	void InitializeTask(const FString& InTaskId, const FText& InTaskDesc, const FText& InTaskName,
		const FString& InData1, const FString& InData2, const FString& InData3, int32 InTotal);
	void SetState(ETaskState NewState);
	void SetProgress(int32 NewProgress);
	UFUNCTION(BlueprintPure, Category="Task")
	FString GetTaskId() const { return TaskId; }
	UFUNCTION(BlueprintPure, Category="Task")
	FString GetData1() const { return Data1; }
	UFUNCTION(BlueprintPure, Category="Task")
	FString GetData2() const { return Data2; }
	UFUNCTION(BlueprintPure, Category="Task")
	FString GetData3() const { return Data3; }

	/** 查询或计算 GetState。 */
	UFUNCTION(BlueprintPure)
	ETaskState GetState() const;
	/** 查询或计算 GetTotal。 */
	UFUNCTION(BlueprintPure)
	int32 GetTotal() const;
	/** 查询或计算 GetProgress。 */
	UFUNCTION(BlueprintPure)
	int32 GetProgress() const;
	/** 查询或计算 GetTaskDesc。 */
	UFUNCTION(BlueprintPure)
	FText GetTaskDesc() const;
	/** 查询或计算 GetTaskName。 */
	UFUNCTION(BlueprintPure)
	FText GetTaskName() const;
	UPROPERTY()
	FTaskParserConfig TaskParserConfig;
};

#define TASK_INIT_CONFIG(ClassName, FTaskCfg)\
void ClassName::Init(FTaskCfg TaskCfg)\
{\
	TaskId = TaskCfg.TaskId;\
	Data1 = TaskCfg.Data1;\
	Data2 = TaskCfg.Data2;\
	Data3 = TaskCfg.Data3;\
	Total = FMath::Max(0, TaskCfg.TargetCount);\
	if(TaskCfg.TaskDesc.IsEmpty()){\
		TaskDesc = TaskParserConfig.TaskDesc;\
	}else{\
		TaskDesc = TaskCfg.TaskDesc;\
	}\
	TaskName = TaskCfg.TaskName;\
}
