// Fill out your copyright notice in the Description page of Project Settings.


#include "BaseTaskParser.h"

void UBaseTaskParser::InitializeTask(const FString& InTaskId, const FText& InTaskDesc, const FText& InTaskName,
	const FString& InData1, const FString& InData2, const FString& InData3, const int32 InTotal)
{
	TaskId = InTaskId;
	TaskDesc = InTaskDesc.IsEmpty() ? TaskParserConfig.TaskDesc : InTaskDesc;
	TaskName = InTaskName;
	Data1 = InData1;
	Data2 = InData2;
	Data3 = InData3;
	Total = FMath::Max(0, InTotal);
}

void UBaseTaskParser::SetState(ETaskState NewState)
{
	if (State != NewState)
	{
		State = NewState;
	}
}

void UBaseTaskParser::SetProgress(const int32 NewProgress)
{
	Progress = FMath::Max(0, NewProgress);
}

ETaskState UBaseTaskParser::GetState() const
{
	return State;
}

int32 UBaseTaskParser::GetProgress() const
{
	return Progress;
}

FText UBaseTaskParser::GetTaskDesc() const
{
	return TaskDesc;
}

FText UBaseTaskParser::GetTaskName() const
{
	return TaskName;
}

int32 UBaseTaskParser::GetTotal() const
{
	return Total;
}
