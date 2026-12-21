// Fill out your copyright notice in the Description page of Project Settings.


#include "BaseTaskComponent.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

#include "Cfgs/TaskComponentConfig.h"
#include "Cfgs/TaskParserConfig.h"
#include "Cfgs/MainTaskConfig.h"
#include "Cfgs/PurificationTaskConfig.h"
#include "Data/TaskConfigDataAsset.h"
#include "Net/UnrealNetwork.h"
#include "Parsers/BaseTaskParser.h"
#include "Parsers/RobotTaskParsers.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Core/SaveGame/SaveDataValidation.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Harvest/Parsers/HarvestTaskParser.h"
#include "Robot/Modules/ShopNPC/CurrencySubsystem.h"
#include "Robot/Modules/Task/TaskNPCInteractionComponent.h"
#include "Robot/Modules/Task/PurificationInteractionComponent.h"
#include "Robot/Modules/Task/TaskTypes.h"
#include "Robot/Modules/WeatherTime/TimeSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Utility/CoreExtendUtil.h"
#include "GameFramework/GameStateBase.h"
#include "TimerManager.h"

namespace
{
	const FName TaskSaveParticipant(TEXT("Task"));
	/** 净化事务阶段写盘的最大重试次数，超过后释放锁并保留日志等待登录恢复。 */
	constexpr int32 MaxPurificationRetries = 60;
	/** 净化阶段重试间隔秒数。 */
	constexpr float PurificationRetryIntervalSeconds = 1.0f;

	int32 GetCurrentTaskDay(const UObject* Context)
	{
		const UWorld* World = Context ? Context->GetWorld() : nullptr;
		const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		const UTimeSubsystem* Time = GameInstance ? GameInstance->GetSubsystem<UTimeSubsystem>() : nullptr;
		const int64 Day = Time ? Time->GetCalendarSnapshot().DayNumber : 1;
		return static_cast<int32>(FMath::Clamp<int64>(Day, 1, MAX_int32));
	}

	TSubclassOf<UBaseTaskParser> GetBuiltInParserClass(const FName TaskType)
	{
		if (TaskType == RobotTaskTypes::HoldItemKillMonster) return UHoldItemKillMonsterTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::HoldItemTalkNPC) return UHoldItemTalkNPCTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::CompleteMainTalkNPC) return UCompleteMainTalkNPCTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::SubmitItem) return USubmitItemTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::KillMonster) return UKillMonsterTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::Build) return UBuildTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::Harvest) return UHarvestTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::Purify) return UPurificationTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::CompleteDailyCount) return UCompleteDailyCountTaskParser::StaticClass();
		if (TaskType == RobotTaskTypes::ReachCurrency) return UReachCurrencyTaskParser::StaticClass();
		return nullptr;
	}

	int32 GetEffectiveTaskTarget(const FMainTaskConfig& Config)
	{
		if (Config.TargetCount > 0) return Config.TargetCount;
		const FName Type(*Config.TaskType);
		if (Type == RobotTaskTypes::SubmitItem || Type == RobotTaskTypes::KillMonster
			|| Type == RobotTaskTypes::Build || Type == RobotTaskTypes::Harvest)
		{
			return FCString::Atoi(*Config.Data2);
		}
		if (Type == RobotTaskTypes::CompleteDailyCount) return FCString::Atoi(*Config.Data1);
		return 1;
	}

	bool MatchesTaskIdList(const FString& ConfiguredIds, const FString& CompletedTaskId)
	{
		if (ConfiguredIds.IsEmpty()) return true;
		FString Normalized = ConfiguredIds.Replace(TEXT(";"), TEXT(","));
		Normalized = Normalized.Replace(TEXT("|"), TEXT(","));
		TArray<FString> Ids;
		Normalized.ParseIntoArray(Ids, TEXT(","), true);
		for (FString& Id : Ids)
		{
			if (Id.TrimStartAndEnd().Equals(CompletedTaskId, ESearchCase::IgnoreCase)) return true;
		}
		return false;
	}

}

bool UTaskSaveGame::ValidateSaveData() const
{
	if (!Super::ValidateSaveData())
	{
		return false;
	}
	for (const TPair<FName, FTaskProgressCollection>& Pair : ProgressByComponent)
	{
		if (Pair.Key.IsNone() || Pair.Value.LastResetDay < 0)
		{
			return false;
		}
		TSet<FString> TaskIds;
		for (const FTaskProgress& Progress : Pair.Value.Progresses)
		{
			if (Progress.TaskId.IsEmpty() || Progress.Progress < 0 || Progress.LastProgressDay < 0
				|| Progress.CreatedDay < 0
				|| static_cast<uint8>(Progress.State) > static_cast<uint8>(ETaskState::Expired)
				|| TaskIds.Contains(Progress.TaskId))
			{
				return false;
			}
			TaskIds.Add(Progress.TaskId);
		}
	}
	for (const TPair<FString, FTaskProgress>& Pair : WorldTaskProgress)
	{
		if (Pair.Key.IsEmpty() || Pair.Value.TaskId != Pair.Key || Pair.Value.Progress < 0
			|| Pair.Value.CreatedDay < 0 || Pair.Value.LastProgressDay < 0
			|| static_cast<uint8>(Pair.Value.State) > static_cast<uint8>(ETaskState::Expired))
		{
			return false;
		}
	}
	for (const TPair<FString, FTaskItemConsumptionJournal>& Pair : PendingItemConsumptions)
	{
		const FTaskItemConsumptionJournal& Journal = Pair.Value;
		if (Pair.Key.IsEmpty() || Journal.TransactionId != Pair.Key || Journal.ComponentKey.IsNone()
			|| Journal.TaskId.IsEmpty() || Journal.ItemId.IsEmpty() || Journal.Count <= 0
			|| Journal.PreviousProgress.TaskId != Journal.TaskId
			|| Journal.TargetProgress.TaskId != Journal.TaskId
			|| Journal.PreviousProgress.Progress < 0
			|| Journal.TargetProgress.Progress < Journal.PreviousProgress.Progress
			|| static_cast<uint8>(Journal.PreviousProgress.State) > static_cast<uint8>(ETaskState::Expired)
			|| static_cast<uint8>(Journal.TargetProgress.State) > static_cast<uint8>(ETaskState::Expired)
			|| !RobotSaveDataValidation::AreItemEntriesValid(Journal.OriginalItems))
		{
			return false;
		}
	}
	for (const TPair<FName, FPurificationTransactionJournal>& Pair : PendingPurifications)
	{
		const FPurificationTransactionJournal& Journal = Pair.Value;
		if (Pair.Key.IsNone() || Journal.PurificationId != Pair.Key || Journal.TransactionId.IsEmpty()
			|| !Journal.UserId.IsValid() || Journal.TaskId.IsEmpty() || Journal.ItemChanges.IsEmpty())
		{
			return false;
		}
		for (const FItemData& Change : Journal.ItemChanges)
		{
			if (Change.ItemId.IsEmpty() || Change.Count >= 0 || Change.Count == MIN_int64)
			{
				return false;
			}
		}
	}
	return true;
}


// Sets default values for this component's properties
UBaseTaskComponent::UBaseTaskComponent(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;

	// ...
}


// Called when the game starts
void UBaseTaskComponent::BeginPlay()
{
	Super::BeginPlay();

	// ...
}


// Called every frame
void UBaseTaskComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

void UBaseTaskComponent::InitializeComponent()
{
	Super::InitializeComponent();
	if (HasAuthority())
	{
		Register();
	}
}

void UBaseTaskComponent::Register()
{
	UDataTable* TaskConfig = GetTaskConfig();
	if (!TaskConfig)
	{
		UE_LOG(LogTemp, Error, TEXT("任务组件缺少任务配置表，Key=%s"), *TaskConfigKey.ToString());
		return;
	}

	TSet<FString> RegisteredTaskIds;
	for (const FName RowName : TaskConfig->GetRowNames())
	{
		if (const FMainTaskConfig* Config = TaskConfig->FindRow<FMainTaskConfig>(RowName, __FUNCTION__))
		{
			if (Config->TaskId.IsEmpty() || Config->TaskType.IsEmpty()
				|| RegisteredTaskIds.Contains(Config->TaskId) || GetEffectiveTaskTarget(*Config) <= 0)
			{
				UE_LOG(LogTemp, Error,
					TEXT("忽略无效任务配置：Row=%s TaskId=%s TaskType=%s Target=%d Duplicate=%s"),
					*RowName.ToString(), *Config->TaskId, *Config->TaskType, GetEffectiveTaskTarget(*Config),
					RegisteredTaskIds.Contains(Config->TaskId) ? TEXT("true") : TEXT("false"));
				continue;
			}
			RegisteredTaskIds.Add(Config->TaskId);
			const bool bRootMain = Config->Category == ETaskCategory::Main && IsMainTaskAvailable(*Config);
			const bool bAutoAccepted = Config->Category == ETaskCategory::Purification
				|| Config->Category == ETaskCategory::Achievement || Config->Category == ETaskCategory::EasterEgg;
			const bool bLegacy = Config->Category == ETaskCategory::Undefined;
			if (bRootMain || bAutoAccepted || bLegacy)
			{
				FTaskProgress& Progress = TaskProgressMap.FindOrAdd(Config->TaskId);
				Progress.TaskId = Config->TaskId;
				if (bAutoAccepted) Progress.State = ETaskState::Progressing;
			}
		}
	}
	TaskProgressMap.GenerateValueArray(ReplicatedTaskProgresses);
	if (UTaskSubsystem* TaskSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
	{
		TaskSubsystem->InitializeTaskComponent(this);
	}
}

bool UBaseTaskComponent::MatchesGameplayEvent(const FMainTaskConfig& Config, const FName& EventType,
	const FString& TargetId, const bool bHasRequiredItem, const bool bPrerequisiteTaskCompleted,
	const int32 DefaultDelta, int32& OutProgressDelta)
{
	OutProgressDelta = DefaultDelta;
	const FName Type(*Config.TaskType);
	if (EventType == RobotTaskEvents::Kill && Type == RobotTaskTypes::KillMonster)
	{
		return Config.Data1.Equals(TargetId, ESearchCase::IgnoreCase);
	}
	if (EventType == RobotTaskEvents::Kill && Type == RobotTaskTypes::HoldItemKillMonster)
	{
		return Config.Data2.Equals(TargetId, ESearchCase::IgnoreCase) && bHasRequiredItem;
	}
	if (EventType == RobotTaskEvents::Building && Type == RobotTaskTypes::Build)
	{
		return Config.Data1.Equals(TargetId, ESearchCase::IgnoreCase);
	}
	if (EventType == RobotTaskEvents::Harvest && Type == RobotTaskTypes::Harvest)
	{
		return Config.Data1.Equals(TargetId, ESearchCase::IgnoreCase);
	}
	if (EventType == RobotTaskEvents::TalkNPC && Type == RobotTaskTypes::HoldItemTalkNPC)
	{
		return Config.Data2.Equals(TargetId, ESearchCase::IgnoreCase) && bHasRequiredItem;
	}
	if (EventType == RobotTaskEvents::TalkNPC && Type == RobotTaskTypes::CompleteMainTalkNPC)
	{
		return (Config.Data2.IsEmpty() || Config.Data2.Equals(TargetId, ESearchCase::IgnoreCase))
			&& bPrerequisiteTaskCompleted;
	}
	if (EventType == RobotTaskEvents::Purify && Type == RobotTaskTypes::Purify)
	{
		return Config.Data1.Equals(TargetId, ESearchCase::IgnoreCase);
	}
	if (EventType == RobotTaskEvents::DailyCompleted && Type == RobotTaskTypes::CompleteDailyCount)
	{
		return true;
	}
	if (EventType == RobotTaskEvents::TaskCompleted && Config.Category == ETaskCategory::Achievement)
	{
		return MatchesTaskIdList(Config.Data1, TargetId);
	}
	if (EventType == RobotTaskEvents::Currency && Type == RobotTaskTypes::ReachCurrency)
	{
		const int64 Required = FCString::Atoi64(*Config.Data1);
		const int64 Current = FCString::Atoi64(*TargetId);
		OutProgressDelta = Config.TargetCount > 0 ? Config.TargetCount : 1;
		return Required > 0 && Current >= Required;
	}
	return false;
}

UBaseTaskParser* UBaseTaskComponent::GetTaskParser(const FString& TaskType)
{
	if (const UTaskConfigDataAsset* TaskConfigDataAsset = GetTaskConfigDataAsset())
	{
		const TObjectPtr<UDataTable> TaskParserDataTable = TaskConfigDataAsset->TaskParserDataTable;
		if (TaskParserDataTable)
		{
			if (const FTaskParserConfig* Cfg = TaskParserDataTable->FindRow<FTaskParserConfig>(FName(TaskType), ""))
			{
				if (const auto Parser = Cast<UClass>(Cfg->ParserClass.TryLoad()))
				{
					FStaticConstructObjectParameters Params(Parser);
					Params.Outer = this;
					const auto TaskParser = static_cast<UBaseTaskParser*>(StaticConstructObject_Internal(Params));
					TaskParser->TaskParserConfig = *Cfg;
					return TaskParser;
				}
			}
		}
	}
	if (const TSubclassOf<UBaseTaskParser> BuiltInClass = GetBuiltInParserClass(FName(TaskType)))
	{
		return NewObject<UBaseTaskParser>(this, BuiltInClass);
	}
	UE_LOG(LogTemp, Error, TEXT("TaskParserConfig/BuiltIn TaskType:%s not found"), *TaskType);
	return nullptr;
}

void UBaseTaskComponent::OnRep_TaskCfgKey()
{
	InitializeClientTasks();
}

void UBaseTaskComponent::OnRep_TaskProgresses()
{
	InitializeClientTasks();
}

void UBaseTaskComponent::InitializeClientTasks()
{
	UDataTable* TaskConfig = GetTaskConfig();
	if (!TaskConfig)
	{
		return;
	}

	TaskMap.Reset();
	for (const FTaskProgress& Progress : ReplicatedTaskProgresses)
	{
		const FMainTaskConfig* Config = FindTaskConfig(Progress.TaskId);
		if (Config)
		{
			if (UBaseTaskParser* Parser = GetTaskParser(Config->TaskType))
			{
				Parser->InitializeTask(Config->TaskId, Config->TaskDesc, Config->TaskName,
					Config->Data1, Config->Data2, Config->Data3, GetEffectiveTaskTarget(*Config));
				TaskMap.Add(Config->TaskId, Parser);
			}
		}
	}
	InitTaskProgress(ReplicatedTaskProgresses);
	OnTaskInitComplete.Broadcast();
}

void UBaseTaskComponent::Server_InitTaskProgress(TArray<FTaskProgress> Progresses)
{
	if (HasAuthority())
	{
		for (const FTaskProgress& Progress : Progresses)
		{
			FTaskProgress* Existing = TaskProgressMap.Find(Progress.TaskId);
			if (!Existing && FindTaskConfig(Progress.TaskId)) Existing = &TaskProgressMap.Add(Progress.TaskId);
			if (!Existing || Progress.Progress < 0 || Progress.CreatedDay < 0
				|| static_cast<uint8>(Progress.State) > static_cast<uint8>(ETaskState::Expired))
			{
				continue;
			}
			*Existing = Progress;
		}
		TaskProgressMap.GenerateValueArray(ReplicatedTaskProgresses);
		if (AActor* Owner = GetOwner())
		{
			Owner->ForceNetUpdate();
		}
	}
}

void UBaseTaskComponent::InitTaskProgress(TArray<FTaskProgress> Progresses)
{
	for (const auto& Progress : Progresses)
	{
		if (const auto Task = TaskMap.Find(Progress.TaskId))
		{
			(*Task)->SetState(Progress.State);
			(*Task)->SetProgress(Progress.Progress);
		}
	}
}

int32 UBaseTaskComponent::GetCurrentGameDay() const
{
	return GetCurrentTaskDay(this);
}

FName UBaseTaskComponent::GetCurrentSeasonId() const
{
	const UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	const UTimeSubsystem* Time = GameInstance ? GameInstance->GetSubsystem<UTimeSubsystem>() : nullptr;
	return Time ? Time->GetCalendarSnapshot().SeasonId : NAME_None;
}

bool UBaseTaskComponent::HasRequiredItem(const FString& ItemId, const int64 Count) const
{
	const UInventoryComponent* Inventory = RobotPlayerComponentUtil::GetInventoryComponent(this);
	return ItemId.IsEmpty() || (Inventory && Count > 0 && Inventory->Server_GetItemCount(ItemId) >= Count);
}

bool UBaseTaskComponent::Server_CreateTask(const FString& TaskId, const bool bAutoAccept)
{
	if (!HasAuthority() || TaskId.IsEmpty() || TaskProgressMap.Contains(TaskId)) return false;
	const FMainTaskConfig* Config = FindTaskConfig(TaskId);
	if (!Config) return false;
	FTaskProgress Progress;
	Progress.TaskId = TaskId;
	Progress.State = bAutoAccept ? ETaskState::Progressing : ETaskState::UnTaken;
	Progress.CreatedDay = Config->Category == ETaskCategory::Daily ? GetCurrentGameDay() : 0;
	Progress.LastProgressDay = Progress.CreatedDay;
	TaskProgressMap.Add(TaskId, Progress);
	TaskProgressMap.GenerateValueArray(ReplicatedTaskProgresses);
	NewProgress = Progress;
	if (AActor* Owner = GetOwner()) Owner->ForceNetUpdate();
	if (UTaskSubsystem* Tasks = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>()) Tasks->SaveTaskComponent(this);
	return true;
}

bool UBaseTaskComponent::IsMainTaskAvailable(const FMainTaskConfig& Config) const
{
	if (Config.Category != ETaskCategory::Main) return false;
	if (!Config.PrerequisiteTaskId.IsEmpty()) return Server_IsTaskCompleted(Config.PrerequisiteTaskId);
	if (Config.TaskGroupId.IsNone() || Config.Stage <= 0) return true;
	UDataTable* Table = const_cast<UBaseTaskComponent*>(this)->GetTaskConfig();
	if (!Table) return false;
	int32 PreviousStage = MIN_int32;
	for (const FName RowName : Table->GetRowNames())
	{
		const FMainTaskConfig* Candidate = Table->FindRow<FMainTaskConfig>(RowName, __FUNCTION__);
		if (Candidate && Candidate->Category == ETaskCategory::Main
			&& Candidate->TaskGroupId == Config.TaskGroupId && Candidate->Stage < Config.Stage)
		{
			PreviousStage = FMath::Max(PreviousStage, Candidate->Stage);
		}
	}
	if (PreviousStage == MIN_int32) return true;
	for (const FName RowName : Table->GetRowNames())
	{
		const FMainTaskConfig* Candidate = Table->FindRow<FMainTaskConfig>(RowName, __FUNCTION__);
		if (Candidate && Candidate->Category == ETaskCategory::Main
			&& Candidate->TaskGroupId == Config.TaskGroupId && Candidate->Stage == PreviousStage
			&& !Server_IsTaskCompleted(Candidate->TaskId)) return false;
	}
	return true;
}

bool UBaseTaskComponent::Server_CreateTasksForNPC(const FName NPCGroupId, const FName SeasonId,
	TArray<FString>& OutCreatedTaskIds)
{
	OutCreatedTaskIds.Reset();
	if (!HasAuthority() || NPCGroupId.IsNone()) return false;
	UDataTable* Table = GetTaskConfig();
	if (!Table) return false;
	for (const FName RowName : Table->GetRowNames())
	{
		const FMainTaskConfig* Config = Table->FindRow<FMainTaskConfig>(RowName, __FUNCTION__);
		if (!Config || Config->NPCGroupId != NPCGroupId || TaskProgressMap.Contains(Config->TaskId)) continue;
		bool bAvailable = false;
		if (Config->Category == ETaskCategory::Daily)
		{
			bAvailable = Config->SeasonId.IsNone() || Config->SeasonId == SeasonId;
		}
		else if (Config->Category == ETaskCategory::Main)
		{
			bAvailable = IsMainTaskAvailable(*Config);
		}
		if (bAvailable && Server_CreateTask(Config->TaskId, false)) OutCreatedTaskIds.Add(Config->TaskId);
	}
	return !OutCreatedTaskIds.IsEmpty();
}

bool UBaseTaskComponent::Server_IsTaskCompleted(const FString& TaskId) const
{
	const FTaskProgress* Progress = TaskProgressMap.Find(TaskId);
	return Progress && Progress->State == ETaskState::Completed;
}

TArray<UBaseTaskParser*> UBaseTaskComponent::Client_GetTasksByParserClass(
	const TSubclassOf<UBaseTaskParser> ParserClass) const
{
	TArray<UBaseTaskParser*> Result;
	if (!ParserClass) return Result;
	for (const TPair<FString, UBaseTaskParser*>& Pair : TaskMap)
	{
		if (IsValid(Pair.Value) && Pair.Value->IsA(ParserClass)) Result.Add(Pair.Value);
	}
	return Result;
}

TArray<UBaseTaskParser*> UBaseTaskComponent::Client_GetTasksByType(const FString& TaskType) const
{
	TArray<UBaseTaskParser*> Result;
	for (const TPair<FString, UBaseTaskParser*>& Pair : TaskMap)
	{
		const FMainTaskConfig* Config = FindTaskConfig(Pair.Key);
		if (Config && Config->TaskType.Equals(TaskType, ESearchCase::IgnoreCase) && IsValid(Pair.Value))
		{
			Result.Add(Pair.Value);
		}
	}
	return Result;
}

void UBaseTaskComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	DOREPLIFETIME_CONDITION(UBaseTaskComponent, TaskConfigKey, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UBaseTaskComponent, ReplicatedTaskProgresses, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UBaseTaskComponent, NewProgress, COND_OwnerOnly);
}

void UBaseTaskComponent::OnRep_NewProgress()
{
	if (const auto Task = TaskMap.Find(NewProgress.TaskId))
	{
		(*Task)->SetState(NewProgress.State);
		(*Task)->SetProgress(NewProgress.Progress);
		OnTaskStateChanged.Broadcast(NewProgress.TaskId, NewProgress.State);
	}
}

void UBaseTaskComponent::Req_SetProgress_Implementation(FTaskProgress Progress)
{
	// 兼容旧接口但拒绝客户端直接推进任务；权威玩法事件必须调用 Server_SetProgress。
	UE_LOG(LogTemp, Warning, TEXT("拒绝客户端直接修改任务进度：%s"), *Progress.TaskId);
}

bool UBaseTaskComponent::Server_SetProgress(FTaskProgress Progress)
{
	if (!HasAuthority() || !RobotPlayerComponentUtil::CanPerformGameplayActions(this))
	{
		return false;
	}
	// 任务进度只能由服务器已有任务向前推进，不能创建任务、倒退进度或越过预完成态。
	FTaskProgress* ExistingProgress = TaskProgressMap.Find(Progress.TaskId);
	if (!ExistingProgress || Progress.Progress < ExistingProgress->Progress
		|| static_cast<uint8>(Progress.State) < static_cast<uint8>(ExistingProgress->State)
		|| static_cast<uint8>(Progress.State) > static_cast<uint8>(ETaskState::PreCompleted))
	{
		return false;
	}
	ExistingProgress->Progress = Progress.Progress;
	ExistingProgress->State = Progress.State;
	ExistingProgress->LastProgressDay = Progress.LastProgressDay;
	NewProgress = *ExistingProgress;
	const int32 ExistingIndex = ReplicatedTaskProgresses.IndexOfByPredicate([&Progress](const FTaskProgress& Item)
	{
		return Item.TaskId == Progress.TaskId;
	});
	if (ExistingIndex != INDEX_NONE)
	{
		ReplicatedTaskProgresses[ExistingIndex] = *ExistingProgress;
	}
	else
	{
		ReplicatedTaskProgresses.Add(*ExistingProgress);
	}
	if (AActor* Owner = GetOwner())
	{
		Owner->ForceNetUpdate();
	}
	if (UTaskSubsystem* TaskSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
	{
		TaskSubsystem->SaveTaskComponent(this);
	}
	return true;
}

bool UBaseTaskComponent::Server_AddProgress(const FString& TaskId, const int32 Delta)
{
	if (!HasAuthority() || !RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		|| TaskId.IsEmpty() || Delta <= 0)
	{
		return false;
	}
	FTaskProgress* ExistingProgress = TaskProgressMap.Find(TaskId);
	const FMainTaskConfig* Config = FindTaskConfig(TaskId);
	if (Config && Config->Category == ETaskCategory::Daily)
	{
		int32 ResetCount = 0;
		Server_ResetDailyTasks(GetCurrentGameDay(), ResetCount);
		if (ResetCount > 0)
		{
			if (UTaskSubsystem* TaskSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
			{
				TaskSubsystem->SaveTaskComponent(this);
			}
		}
		ExistingProgress = TaskProgressMap.Find(TaskId);
	}
	const int32 EffectiveTarget = Config ? GetEffectiveTaskTarget(*Config) : 0;
	if (!ExistingProgress || !Config || EffectiveTarget <= 0
		|| ExistingProgress->State != ETaskState::Progressing
		|| ExistingProgress->Progress >= EffectiveTarget)
	{
		return false;
	}

	FTaskProgress Updated = *ExistingProgress;
	Updated.Progress = Delta > EffectiveTarget - Updated.Progress
		? EffectiveTarget : Updated.Progress + Delta;
	if (Updated.Progress >= EffectiveTarget)
	{
		Updated.State = ETaskState::PreCompleted;
	}
	const bool bUpdated = Server_SetProgress(Updated);
	if (bUpdated && Updated.State == ETaskState::PreCompleted && Config->Rewards.IsEmpty())
	{
		Server_CompleteTask(TaskId);
	}
	return bUpdated;
}

bool UBaseTaskComponent::Server_HandleGameplayEvent(const FName& EventType, const FString& TargetId,
	const int32 Delta)
{
	if (!HasAuthority() || EventType.IsNone() || Delta <= 0
		|| !RobotPlayerComponentUtil::CanPerformGameplayActions(this))
	{
		return false;
	}

	UDataTable* TaskConfig = GetTaskConfig();
	if (!TaskConfig)
	{
		return false;
	}

	bool bProgressed = false;
	for (const FName RowName : TaskConfig->GetRowNames())
	{
		const FMainTaskConfig* Config = TaskConfig->FindRow<FMainTaskConfig>(RowName, __FUNCTION__);
		if (!Config || !TaskProgressMap.Contains(Config->TaskId))
		{
			continue;
		}
		const FName Type(*Config->TaskType);
		int32 ProgressDelta = Delta;
		const bool bMatches = MatchesGameplayEvent(*Config, EventType, TargetId,
			HasRequiredItem(Config->Data1), Server_IsTaskCompleted(Config->Data1), Delta, ProgressDelta);
		if (!bMatches)
		{
			continue;
		}
		const FTaskProgress* CurrentProgress = TaskProgressMap.Find(Config->TaskId);
		if (!CurrentProgress || CurrentProgress->State != ETaskState::Progressing) continue;
		const bool bConsumesItemOnCompletion = Type == RobotTaskTypes::HoldItemKillMonster
			|| Type == RobotTaskTypes::HoldItemTalkNPC;
		const int32 CompletionTarget = GetEffectiveTaskTarget(*Config);
		const bool bWillComplete = CurrentProgress->Progress >= CompletionTarget - ProgressDelta;
		if (bConsumesItemOnCompletion && bWillComplete && !Config->Data1.IsEmpty())
		{
			UTaskSubsystem* Tasks = GetWorld() && GetWorld()->GetGameInstance()
				? GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>() : nullptr;
			if (Tasks && Tasks->BeginItemConsumption(this, Config->TaskId, Config->Data1, 1, ProgressDelta))
			{
				bProgressed = true;
			}
			continue;
		}
		bProgressed = Server_AddProgress(Config->TaskId, ProgressDelta) || bProgressed;
	}
	return bProgressed;
}

bool UBaseTaskComponent::Server_AcceptTask(const FString& TaskId)
{
	if (!HasAuthority() || !RobotPlayerComponentUtil::CanPerformGameplayActions(this) || TaskId.IsEmpty())
	{
		return false;
	}
	const FMainTaskConfig* Config = FindTaskConfig(TaskId);
	if (!Config)
	{
		return false;
	}
	if (Config->Category == ETaskCategory::Daily)
	{
		int32 ResetCount = 0;
		Server_ResetDailyTasks(GetCurrentGameDay(), ResetCount);
	}
	FTaskProgress* ExistingProgress = TaskProgressMap.Find(TaskId);
	if (!ExistingProgress || ExistingProgress->State != ETaskState::UnTaken)
	{
		return false;
	}
	FTaskProgress Updated = *ExistingProgress;
	Updated.State = ETaskState::Progressing;
	if (Config->Category == ETaskCategory::Daily)
	{
		Updated.LastProgressDay = GetCurrentGameDay();
	}
	return Server_SetProgress(Updated);
}

void UBaseTaskComponent::ApplyTransactionProgress(const FTaskProgress& Progress)
{
	if (!HasAuthority() || Progress.TaskId.IsEmpty())
	{
		return;
	}
	TaskProgressMap.FindOrAdd(Progress.TaskId) = Progress;
	NewProgress = Progress;
	TaskProgressMap.GenerateValueArray(ReplicatedTaskProgresses);
	if (AActor* Owner = GetOwner())
	{
		Owner->ForceNetUpdate();
	}
}

bool UBaseTaskComponent::Server_SubmitTask(const FString& TaskId, const FName NPCId)
{
	const FMainTaskConfig* Config = FindTaskConfig(TaskId);
	FTaskProgress* Progress = TaskProgressMap.Find(TaskId);
	if (!HasAuthority() || !Config || !Progress || Progress->State != ETaskState::Progressing) return false;
	if (!Config->Data3.IsEmpty() && !Config->Data3.Equals(NPCId.ToString(), ESearchCase::IgnoreCase)) return false;
	if (FName(*Config->TaskType) != RobotTaskTypes::SubmitItem) return false;
	const int64 RequiredCount = FMath::Max<int64>(1, FCString::Atoi64(*Config->Data2));
	UTaskSubsystem* Tasks = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>() : nullptr;
	return Tasks && Tasks->BeginItemConsumption(this, TaskId, Config->Data1, RequiredCount,
		static_cast<int32>(FMath::Min<int64>(RequiredCount, MAX_int32)));
}

bool UBaseTaskComponent::Server_CompleteTask(const FString& TaskId)
{
	FTaskProgress* Progress = TaskProgressMap.Find(TaskId);
	const FMainTaskConfig* Config = FindTaskConfig(TaskId);
	if (!HasAuthority() || !Progress || !Config || Progress->State != ETaskState::PreCompleted) return false;
	Progress->State = ETaskState::Completed;
	NewProgress = *Progress;
	TaskProgressMap.GenerateValueArray(ReplicatedTaskProgresses);
	if (AActor* Owner = GetOwner()) Owner->ForceNetUpdate();
	if (UTaskSubsystem* Tasks = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
	{
		const TWeakObjectPtr<UBaseTaskComponent> WeakThis(this);
		Tasks->SaveTaskComponent(this, [WeakThis, TaskId](const bool bSaved)
		{
			UBaseTaskComponent* Component = WeakThis.Get();
			if (!Component) return;
			if (!bSaved)
			{
				if (FTaskProgress* Current = Component->TaskProgressMap.Find(TaskId))
				{
					Current->State = ETaskState::PreCompleted;
					Component->TaskProgressMap.GenerateValueArray(Component->ReplicatedTaskProgresses);
					if (AActor* Owner = Component->GetOwner()) Owner->ForceNetUpdate();
				}
				return;
			}
			if (const FMainTaskConfig* Completed = Component->FindTaskConfig(TaskId))
			{
				Component->NotifyTaskCompleted(*Completed);
			}
		});
		return true;
	}
	Progress->State = ETaskState::PreCompleted;
	TaskProgressMap.GenerateValueArray(ReplicatedTaskProgresses);
	return false;
}

void UBaseTaskComponent::NotifyTaskCompleted(const FMainTaskConfig& Config)
{
	UTaskSubsystem* Tasks = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>();
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this, false);
	if (Config.Category == ETaskCategory::Main)
	{
		if (UDataTable* Table = GetTaskConfig())
		{
			for (const FName Row : Table->GetRowNames())
			{
				const FMainTaskConfig* Next = Table->FindRow<FMainTaskConfig>(Row, __FUNCTION__);
				if (Next && Next->Category == ETaskCategory::Main
					&& !TaskProgressMap.Contains(Next->TaskId) && IsMainTaskAvailable(*Next))
				{
					Server_CreateTask(Next->TaskId, false);
				}
			}
		}
	}
	if (Tasks && UserId.IsValid()
		&& (Config.Category == ETaskCategory::Main || Config.Category == ETaskCategory::Daily
			|| Config.Category == ETaskCategory::EasterEgg))
	{
		Tasks->Server_NotifyGameplayEvent(UserId, RobotTaskEvents::TaskCompleted, Config.TaskId);
		if (Config.Category == ETaskCategory::Daily)
		{
			Tasks->Server_NotifyGameplayEvent(UserId, RobotTaskEvents::DailyCompleted, Config.TaskId);
		}
	}
}

bool UBaseTaskComponent::Server_ClaimReward(const FString& TaskId)
{
	if (!HasAuthority() || !RobotPlayerComponentUtil::CanPerformGameplayActions(this) || TaskId.IsEmpty())
	{
		return false;
	}
	FTaskProgress* ExistingProgress = TaskProgressMap.Find(TaskId);
	const FMainTaskConfig* Config = FindTaskConfig(TaskId);
	if (Config && Config->Category == ETaskCategory::Daily)
	{
		int32 ResetCount = 0;
		Server_ResetDailyTasks(GetCurrentGameDay(), ResetCount);
		if (ResetCount > 0)
		{
			if (UTaskSubsystem* TaskSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
			{
				TaskSubsystem->SaveTaskComponent(this);
			}
		}
		ExistingProgress = TaskProgressMap.Find(TaskId);
	}
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this);
	if (!ExistingProgress || !Config || !UserId.IsValid()
		|| ExistingProgress->State != ETaskState::PreCompleted
		|| Config->Category == ETaskCategory::Undefined)
	{
		return false;
	}

	const FString ClaimScope = Config->Category == ETaskCategory::Daily
		? FString::FromInt(GetCurrentGameDay()) : TEXT("Lifetime");
	const FString ClaimId = FString::Printf(TEXT("TaskReward|%s|%s|%s|%s"),
		*RobotPlayerIdentity::MakeKey(UserId), *TaskConfigKey.ToString(), *TaskId, *ClaimScope);
	if (PendingRewardClaims.Contains(ClaimId))
	{
		return false;
	}
	const TArray<FIdCount> Rewards = UCoreExtendUtil::ParseIdCountFromString(Config->Rewards);
	UInventorySubsystem* InventorySubsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (Config->Rewards.IsEmpty())
	{
		return Server_CompleteTask(TaskId);
	}
	if (Rewards.IsEmpty())
	{
		// Allow a derived task component to own a non-item reward specification. The
		// override is responsible for granting it and completing the task exactly once.
		return Server_TryGrantTaskReward(TaskId, Config->Rewards, ClaimId);
	}
	if (!InventorySubsystem)
	{
		return false;
	}
	TArray<FItemData> RewardChanges;
	RewardChanges.Reserve(Rewards.Num());
	for (const FIdCount& Reward : Rewards)
	{
		if (Reward.Id.IsEmpty() || Reward.Count <= 0)
		{
			return false;
		}
		FItemData& Change = RewardChanges.AddDefaulted_GetRef();
		Change.Slot = INDEX_NONE;
		Change.ItemId = Reward.Id;
		Change.Count = Reward.Count;
		Change.Value = InventorySubsystem->GetTotalValue(Reward.Id);
	}
	PendingRewardClaims.Add(ClaimId);
	const TWeakObjectPtr<UBaseTaskComponent> WeakThis(this);
	InventorySubsystem->ApplyInventoryBatchTransaction(UserId, ClaimId, RewardChanges,
		[WeakThis, TaskId, ClaimId](const bool bSaved)
	{
		if (UBaseTaskComponent* Component = WeakThis.Get())
		{
			Component->CompleteRewardClaim(TaskId, ClaimId, bSaved);
		}
	});
	return true;
}

void UBaseTaskComponent::CompleteRewardClaim(const FString& TaskId, const FString& ClaimId,
	const bool bInventorySaved)
{
	PendingRewardClaims.Remove(ClaimId);
	if (!bInventorySaved || !HasAuthority())
	{
		return;
	}
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this);
	UInventorySubsystem* InventorySubsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	FTaskProgress* ExistingProgress = TaskProgressMap.Find(TaskId);
	if (!ExistingProgress || ExistingProgress->State != ETaskState::PreCompleted)
	{
		// 每日边界可能已重置；奖励事务已经以旧日期 ClaimId 提交，只清理回执，不覆盖新一天进度。
		if (InventorySubsystem)
		{
			InventorySubsystem->FinalizeInventoryTransaction(UserId, ClaimId);
		}
		return;
	}
	ExistingProgress->State = ETaskState::Completed;
	NewProgress = *ExistingProgress;
	const int32 ExistingIndex = ReplicatedTaskProgresses.IndexOfByPredicate([&TaskId](const FTaskProgress& Item)
	{
		return Item.TaskId == TaskId;
	});
	if (ExistingIndex != INDEX_NONE)
	{
		ReplicatedTaskProgresses[ExistingIndex] = *ExistingProgress;
	}
	if (AActor* Owner = GetOwner())
	{
		Owner->ForceNetUpdate();
	}
	UTaskSubsystem* TaskSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>();
	if (!TaskSubsystem)
	{
		ExistingProgress->State = ETaskState::PreCompleted;
		return;
	}
	const TWeakObjectPtr<UBaseTaskComponent> WeakThis(this);
	const TWeakObjectPtr<UInventorySubsystem> WeakInventory(InventorySubsystem);
	TaskSubsystem->SaveTaskComponent(this,
		[WeakThis, WeakInventory, UserId, TaskId, ClaimId](const bool bTaskSaved)
		{
			UBaseTaskComponent* Component = WeakThis.Get();
			if (!Component)
			{
				return;
			}
			if (!bTaskSaved)
			{
				if (FTaskProgress* Progress = Component->TaskProgressMap.Find(TaskId))
				{
					Progress->State = ETaskState::PreCompleted;
					Component->TaskProgressMap.GenerateValueArray(Component->ReplicatedTaskProgresses);
				}
				return;
			}
			if (WeakInventory.IsValid())
			{
				WeakInventory->FinalizeInventoryTransaction(UserId, ClaimId);
			}
			if (const FMainTaskConfig* Completed = Component->FindTaskConfig(TaskId))
			{
				Component->NotifyTaskCompleted(*Completed);
			}
		});
}

void UBaseTaskComponent::Req_InteractTaskNPC_Implementation(AActor* NPCActor)
{
	UTaskNPCInteractionComponent* NPC = IsValid(NPCActor)
		? NPCActor->GetComponentByClass<UTaskNPCInteractionComponent>() : nullptr;
	ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	if (!NPC || !NPC->Server_CanInteract(PlayerState)) return;
	TArray<FString> Created;
	Server_CreateTasksForNPC(NPC->GetNPCGroupId(), GetCurrentSeasonId(), Created);
	Server_HandleGameplayEvent(RobotTaskEvents::TalkNPC, NPC->GetNPCId().ToString(), 1);
}

void UBaseTaskComponent::Req_AcceptTask_Implementation(const FString& TaskId)
{
	Server_AcceptTask(TaskId);
}

void UBaseTaskComponent::Req_CompleteTask_Implementation(AActor* NPCActor, const FString& TaskId)
{
	UTaskNPCInteractionComponent* NPC = IsValid(NPCActor)
		? NPCActor->GetComponentByClass<UTaskNPCInteractionComponent>() : nullptr;
	ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	if (!NPC || !NPC->Server_CanInteract(PlayerState)) return;
	const FTaskProgress* Progress = TaskProgressMap.Find(TaskId);
	if (Progress && Progress->State == ETaskState::PreCompleted)
	{
		Server_ClaimReward(TaskId);
	}
	else
	{
		Server_SubmitTask(TaskId, NPC->GetNPCId());
	}
}

void UBaseTaskComponent::Req_ClaimTaskReward_Implementation(AActor* NPCActor, const FString& TaskId)
{
	UTaskNPCInteractionComponent* NPC = IsValid(NPCActor)
		? NPCActor->GetComponentByClass<UTaskNPCInteractionComponent>() : nullptr;
	ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	if (NPC && NPC->Server_CanInteract(PlayerState)) Server_ClaimReward(TaskId);
}

void UBaseTaskComponent::Req_SubmitPurification_Implementation(AActor* PurificationActor)
{
	UPurificationInteractionComponent* Purification = IsValid(PurificationActor)
		? PurificationActor->GetComponentByClass<UPurificationInteractionComponent>() : nullptr;
	ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	if (!Purification || !Purification->Server_CanInteract(PlayerState)) return;
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this);
	if (UTaskSubsystem* Tasks = GetWorld()->GetGameInstance()->GetSubsystem<UTaskSubsystem>())
	{
		Tasks->Server_SubmitPurification(UserId, Purification->GetPurificationId());
	}
}

bool UBaseTaskComponent::Server_ResetDailyTasks(const int32 CurrentDay, int32& OutResetCount)
{
	OutResetCount = 0;
	if (!HasAuthority() || CurrentDay <= 0)
	{
		return false;
	}
	UDataTable* TaskConfig = GetTaskConfig();
	if (!TaskConfig)
	{
		return false;
	}
	TArray<FString> ExpiredIds;
	for (const TPair<FString, FTaskProgress>& Pair : TaskProgressMap)
	{
		const FMainTaskConfig* Config = FindTaskConfig(Pair.Key);
		if (!Config || Config->Category != ETaskCategory::Daily)
		{
			continue;
		}
		if (Pair.Value.CreatedDay != CurrentDay)
		{
			ExpiredIds.Add(Pair.Key);
		}
	}
	for (const FString& TaskId : ExpiredIds)
	{
		TaskProgressMap.Remove(TaskId);
		++OutResetCount;
	}
	if (OutResetCount > 0)
	{
		TaskProgressMap.GenerateValueArray(ReplicatedTaskProgresses);
		if (AActor* Owner = GetOwner())
		{
			Owner->ForceNetUpdate();
		}
	}
	return true;
}

bool UBaseTaskComponent::Server_TryGrantTaskReward_Implementation(const FString& TaskId,
	const FString& RewardSpec, const FString& ClaimId)
{
	// 标准 Rewards 已由 Server_ClaimReward 使用 UCoreExtendUtil 解析并事务发放。
	// 该事件仅保留给后续非物品奖励扩展，基础实现不重复发放。
	return false;
}

const FMainTaskConfig* UBaseTaskComponent::FindTaskConfig(const FString& TaskId) const
{
	UBaseTaskComponent* MutableThis = const_cast<UBaseTaskComponent*>(this);
	if (UDataTable* TaskConfig = MutableThis->GetTaskConfig())
	{
		for (const FName RowName : TaskConfig->GetRowNames())
		{
			if (const FMainTaskConfig* Config = TaskConfig->FindRow<FMainTaskConfig>(RowName, __FUNCTION__))
			{
				if (Config->TaskId.Equals(TaskId, ESearchCase::CaseSensitive))
				{
					return Config;
				}
			}
		}
	}
	return nullptr;
}

UDataTable* UBaseTaskComponent::GetTaskConfig()
{
	if (const UTaskConfigDataAsset* TaskConfigDataAsset = GetTaskConfigDataAsset())
	{
		if (const TObjectPtr<UDataTable> TaskComponentConfigDataTable = TaskConfigDataAsset->TaskComponentConfigDataTable)
		{
			if (const auto Cfg = TaskComponentConfigDataTable->FindRow<FTaskComponentConfig>(TaskConfigKey, ""))
			{
				return Cfg->TaskDataTable;
			}
		}
	}
	return nullptr;
}

CONFIG_DATA_ASSET(UBaseTaskComponent, TaskConfigDataAsset, UTaskConfigDataAsset::GetTaskConfigDataAssetName())

void UTaskSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
	EnsureDailyResetTimer();
}

void UTaskSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerPlayerReady.RemoveAll(this);
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(DailyResetTimer);
	}
	PendingPurificationIds.Reset();
	bWorldTasksLoading = false;
	bWorldTasksReady = false;
	Super::Deinitialize();
}

FString UTaskSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_Task);
}

FString UTaskSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid()) return Super::GetSaveOwnerKey(UserId);
	const UWorldContextSubsystem* Context = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UWorldContextSubsystem>() : nullptr;
	const FString Namespace = Context ? Context->GetWorldSaveNamespace() : FString();
	return Namespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *Namespace);
}

ERobotSaveScope UTaskSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

TSubclassOf<UBaseSaveGame> UTaskSubsystem::GetSaveGameClass()
{
	return UTaskSaveGame::StaticClass();
}

ARobotPlayerState* UTaskSubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || !GetWorld() || !GetWorld()->GetGameState())
	{
		return nullptr;
	}
	for (APlayerState* PlayerState : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* RobotPlayerState = Cast<ARobotPlayerState>(PlayerState);
		if (RobotPlayerState && RobotPlayerIdentity::Matches(RobotPlayerState->GetUniqueId(), UserId))
		{
			return RobotPlayerState;
		}
	}
	return nullptr;
}

void UTaskSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		TInlineComponentArray<UBaseTaskComponent*> Components(PlayerState);
		for (UBaseTaskComponent* Component : Components)
		{
			InitializeTaskComponent(Component);
		}
	}
}

void UTaskSubsystem::InitializeTaskComponent(UBaseTaskComponent* Component)
{
	ARobotPlayerState* PlayerState = Component ? Cast<ARobotPlayerState>(Component->GetOwner()) : nullptr;
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid() || Component->TaskConfigKey.IsNone())
	{
		return;
	}
	if (UTaskSaveGame* SaveGame = GetSaveGame<UTaskSaveGame>(PlayerState->GetUniqueId()))
	{
		FTaskProgressCollection* SavedProgress = SaveGame->ProgressByComponent.Find(Component->TaskConfigKey);
		if (SavedProgress)
		{
			Component->Server_InitTaskProgress(SavedProgress->Progresses);
		}
		const int32 CurrentDay = GetCurrentTaskDay(this);
		const int32 PreviousResetDay = SavedProgress ? SavedProgress->LastResetDay : 0;
		int32 ResetCount = 0;
		if (Component->Server_ResetDailyTasks(CurrentDay, ResetCount))
		{
			FTaskProgressCollection& Collection = SaveGame->ProgressByComponent.FindOrAdd(Component->TaskConfigKey);
			Collection.LastResetDay = CurrentDay;
			Component->TaskProgressMap.GenerateValueArray(Collection.Progresses);
			if (ResetCount > 0 || PreviousResetDay != CurrentDay)
			{
				ServerSaveGame(PlayerState->GetUniqueId());
			}
		}
	}
	if (const UTaskSaveGame* WorldSave = GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl()))
	{
		for (const TPair<FString, FTaskProgress>& Pair : WorldSave->WorldTaskProgress)
		{
			if (Component->FindTaskConfig(Pair.Key))
			{
				Component->TaskProgressMap.FindOrAdd(Pair.Key) =
					MakePlayerWorldTaskProgress(Component, Pair.Key, Pair.Value);
			}
		}
		Component->TaskProgressMap.GenerateValueArray(Component->ReplicatedTaskProgresses);
	}
}

FTaskProgress UTaskSubsystem::MakePlayerWorldTaskProgress(UBaseTaskComponent* Component,
	const FString& TaskId, const FTaskProgress& WorldProgress) const
{
	const FTaskProgress* Existing = Component ? Component->TaskProgressMap.Find(TaskId) : nullptr;
	if (Existing && Existing->State == ETaskState::Completed)
	{
		// A player who already claimed the shared task reward must never be downgraded
		// to PreCompleted when the world completion is mirrored again after login.
		return *Existing;
	}
	FTaskProgress Result = WorldProgress;
	const FMainTaskConfig* Config = Component ? Component->FindTaskConfig(TaskId) : nullptr;
	if (Config && FName(*Config->TaskType) == RobotTaskTypes::Purify
		&& WorldProgress.State == ETaskState::Completed && !Config->Rewards.IsEmpty())
	{
		Result.State = ETaskState::PreCompleted;
	}
	return Result;
}

void UTaskSubsystem::Server_NotifyGameplayEvent(const FUniqueNetIdRepl& UserId, const FName& EventType,
	const FString& TargetId, const int32 Delta)
{
	if (!GetWorld() || GetWorld()->GetNetMode() == NM_Client
		|| !UserId.IsValid() || EventType.IsNone() || Delta <= 0)
	{
		return;
	}
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	if (!PlayerState)
	{
		return;
	}
	TInlineComponentArray<UBaseTaskComponent*> Components(PlayerState);
	for (UBaseTaskComponent* Component : Components)
	{
		if (IsValid(Component))
		{
			Component->Server_HandleGameplayEvent(EventType, TargetId, Delta);
		}
	}
}

void UTaskSubsystem::EnsureWorldTasksLoaded()
{
	if (bWorldTasksReady || bWorldTasksLoading) return;
	if (GetSaveOwnerKey(FUniqueNetIdRepl()).IsEmpty()) return;
	bWorldTasksLoading = true;
	Server_LoadSaveGame(FUniqueNetIdRepl(), [this](const bool bSucceeded, UBaseSaveGame* SaveGame)
	{
		bWorldTasksLoading = false;
		const UTaskSaveGame* WorldSave = GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl());
		bWorldTasksReady = bSucceeded && Cast<UTaskSaveGame>(SaveGame) != nullptr && WorldSave != nullptr;
		if (WorldSave)
		{
			for (const TPair<FName, FPurificationTransactionJournal>& Pending : WorldSave->PendingPurifications)
			{
				PendingPurificationIds.Add(Pending.Key);
			}
			for (const TPair<FString, FTaskProgress>& Pair : WorldSave->WorldTaskProgress)
			{
				ApplyWorldTaskProgressToPlayers(Pair.Key, Pair.Value);
			}
			// 世界任务档可能晚于玩家档完成。只对已经通过全部加载屏障的玩家恢复，
			// 避免背包尚未准备时误回滚，同时保证首次登录不会永久漏掉净化事务。
			UServerSubsystem* Server = GetGameInstance()
				? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
			if (Server && GetWorld() && GetWorld()->GetGameState())
			{
				for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
				{
					if (const ARobotPlayerState* State = Cast<ARobotPlayerState>(Candidate);
						State && State->GetUniqueId().IsValid()
						&& Server->IsPlayerReady(State->GetUniqueId()))
					{
						RecoverPendingPurifications(State->GetUniqueId());
					}
				}
			}
		}
	});
}

bool UTaskSubsystem::IsPurificationCompleted(const FName PurificationId) const
{
	if (PurificationId.IsNone()) return false;
	UDataAssetSubsystem* Assets = GetGameInstance() ? GetGameInstance()->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	UTaskConfigDataAsset* ConfigAsset = nullptr;
	if (!Assets || !Assets->GetConfigDataAsset(UTaskConfigDataAsset::GetTaskConfigDataAssetName(), ConfigAsset)
		|| !ConfigAsset || !ConfigAsset->PurificationConfigDataTable) return false;
	const FPurificationTaskConfig* Config = ConfigAsset->PurificationConfigDataTable
		->FindRow<FPurificationTaskConfig>(PurificationId, __FUNCTION__);
	const UTaskSaveGame* Save = const_cast<UTaskSubsystem*>(this)
		->GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl());
	const FTaskProgress* Progress = Config && Save ? Save->WorldTaskProgress.Find(Config->TaskId) : nullptr;
	return Progress && Progress->State == ETaskState::Completed;
}

void UTaskSubsystem::ApplyWorldTaskProgressToPlayers(const FString& TaskId, const FTaskProgress& Progress)
{
	if (!GetWorld() || !GetWorld()->GetGameState()) return;
	for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* State = Cast<ARobotPlayerState>(Candidate);
		if (!State) continue;
		TInlineComponentArray<UBaseTaskComponent*> Components(State);
		for (UBaseTaskComponent* Component : Components)
		{
			if (Component && Component->FindTaskConfig(TaskId))
			{
				const FTaskProgress PlayerProgress = MakePlayerWorldTaskProgress(Component, TaskId, Progress);
				Component->TaskProgressMap.FindOrAdd(TaskId) = PlayerProgress;
				Component->TaskProgressMap.GenerateValueArray(Component->ReplicatedTaskProgresses);
				Component->NewProgress = PlayerProgress;
				State->ForceNetUpdate();
			}
		}
	}
}

void UTaskSubsystem::Server_SubmitPurification(const FUniqueNetIdRepl& UserId, const FName PurificationId,
	const FRobotWriteSaveCallback& Callback)
{
	EnsureWorldTasksLoaded();
	UDataAssetSubsystem* Assets = GetGameInstance() ? GetGameInstance()->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	UTaskConfigDataAsset* ConfigAsset = nullptr;
	UTaskSaveGame* WorldSave = GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl());
	if (!bWorldTasksReady || !UserId.IsValid() || PurificationId.IsNone() || !WorldSave
		|| PendingPurificationIds.Contains(PurificationId)
		|| WorldSave->PendingPurifications.Contains(PurificationId) || IsPurificationCompleted(PurificationId)
		|| !Assets || !Assets->GetConfigDataAsset(UTaskConfigDataAsset::GetTaskConfigDataAssetName(), ConfigAsset)
		|| !ConfigAsset || !ConfigAsset->PurificationConfigDataTable)
	{
		if (Callback) Callback(false);
		return;
	}
	const FPurificationTaskConfig* Config = ConfigAsset->PurificationConfigDataTable
		->FindRow<FPurificationTaskConfig>(PurificationId, __FUNCTION__);
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!Config || Config->TaskId.IsEmpty() || Config->RequiredItems.IsEmpty() || !Inventory)
	{
		if (Callback) Callback(false);
		return;
	}
	// Purification is world-shared, while reward claiming remains per player. Validate
	// that both configuration tables point at the same stable task and area ids.
	bool bFoundPlayerTask = false;
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		TInlineComponentArray<UBaseTaskComponent*> Components(PlayerState);
		for (UBaseTaskComponent* Component : Components)
		{
			const FMainTaskConfig* TaskConfig = Component ? Component->FindTaskConfig(Config->TaskId) : nullptr;
			if (!TaskConfig) continue;
			bFoundPlayerTask = true;
			if (FName(*TaskConfig->TaskType) != RobotTaskTypes::Purify
				|| !TaskConfig->Data1.Equals(PurificationId.ToString(), ESearchCase::IgnoreCase))
			{
				UE_LOG(LogTemp, Error,
					TEXT("净化任务配置不一致：PurificationId=%s TaskId=%s"),
					*PurificationId.ToString(), *Config->TaskId);
				if (Callback) Callback(false);
				return;
			}
		}
	}
	if (!bFoundPlayerTask)
	{
		UE_LOG(LogTemp, Error, TEXT("净化配置引用了不存在的玩家任务：PurificationId=%s TaskId=%s"),
			*PurificationId.ToString(), *Config->TaskId);
		if (Callback) Callback(false);
		return;
	}
	PendingPurificationIds.Add(PurificationId);
	TArray<FItemData> Changes;
	for (const FIdCount& Required : Config->RequiredItems)
	{
		if (Required.Id.IsEmpty() || Required.Count <= 0)
		{
			PendingPurificationIds.Remove(PurificationId);
			if (Callback) Callback(false);
			return;
		}
		FItemData& Change = Changes.AddDefaulted_GetRef();
		Change.Slot = INDEX_NONE;
		Change.ItemId = Required.Id;
		Change.Count = -Required.Count;
		Change.Value = Inventory->GetTotalValue(Required.Id);
	}
	const FString TransactionId = FString::Printf(TEXT("Purification|%s|%s"),
		*PurificationId.ToString(), *RobotPlayerIdentity::MakeKey(UserId));
	FPurificationTransactionJournal Journal;
	Journal.TransactionId = TransactionId;
	Journal.UserId = UserId;
	Journal.PurificationId = PurificationId;
	Journal.TaskId = Config->TaskId;
	Journal.ItemChanges = Changes;
	WorldSave->PendingPurifications.Add(PurificationId, Journal);
	const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), WorldSave,
		[WeakThis, UserId, PurificationId, Callback](const bool bPrepared)
	{
		UTaskSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem || !bPrepared)
		{
			if (Subsystem)
			{
				Subsystem->PendingPurificationIds.Remove(PurificationId);
				if (UTaskSaveGame* Save = Subsystem->GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl()))
				{
					Save->PendingPurifications.Remove(PurificationId);
				}
			}
			if (Callback) Callback(false);
			return;
		}
		Subsystem->ContinuePurification(UserId, PurificationId, Callback);
	});
}

void UTaskSubsystem::ContinuePurification(const FUniqueNetIdRepl& UserId, const FName PurificationId,
	const FRobotWriteSaveCallback& Callback)
{
	UTaskSaveGame* WorldSave = GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl());
	FPurificationTransactionJournal* Journal = WorldSave
		? WorldSave->PendingPurifications.Find(PurificationId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!WorldSave || !Journal || !Inventory || !RobotPlayerIdentity::Matches(Journal->UserId, UserId))
	{
		PendingPurificationIds.Remove(PurificationId);
		if (Callback) Callback(false);
		return;
	}
	PendingPurificationIds.Add(PurificationId);
	if (!Journal->bInventoryCommitted)
	{
		const FString TransactionId = Journal->TransactionId;
		const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
		Inventory->ApplyInventoryBatchTransaction(UserId, TransactionId, Journal->ItemChanges,
			[WeakThis, UserId, PurificationId, Callback](const bool bInventorySaved)
		{
			UTaskSubsystem* Subsystem = WeakThis.Get();
			UTaskSaveGame* Save = Subsystem
				? Subsystem->GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl()) : nullptr;
			FPurificationTransactionJournal* CurrentJournal = Save
				? Save->PendingPurifications.Find(PurificationId) : nullptr;
			if (!Subsystem || !Save || !CurrentJournal)
			{
				if (Callback) Callback(false);
				return;
			}
			if (!bInventorySaved)
			{
				Save->PendingPurifications.Remove(PurificationId);
				Subsystem->PurificationRetryCounts.Remove(PurificationId);
				Subsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), Save,
					[WeakThis, PurificationId, Callback](const bool)
					{
						if (UTaskSubsystem* Current = WeakThis.Get())
						{
							Current->PendingPurificationIds.Remove(PurificationId);
						}
						if (Callback) Callback(false);
					});
				return;
			}
			CurrentJournal->bInventoryCommitted = true;
			Subsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), Save,
				[WeakThis, UserId, PurificationId, Callback](const bool bPhaseSaved)
				{
					if (UTaskSubsystem* Current = WeakThis.Get())
					{
						// 道具已扣且日志仍在，阶段写盘失败必须本会话内续接重试，否则再次提交会被拒。
						if (bPhaseSaved) Current->ContinuePurification(UserId, PurificationId, Callback);
						else Current->SchedulePurificationRetry(UserId, PurificationId, Callback);
					}
					else if (Callback)
					{
						Callback(false);
					}
				});
		});
		return;
	}

	FTaskProgress& Progress = WorldSave->WorldTaskProgress.FindOrAdd(Journal->TaskId);
	Progress.TaskId = Journal->TaskId;
	Progress.Progress = 1;
	Progress.State = ETaskState::Completed;
	const FString TaskId = Journal->TaskId;
	const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), WorldSave,
		[WeakThis, UserId, PurificationId, TaskId, Progress, Callback](const bool bWorldSaved)
		{
			UTaskSubsystem* Current = WeakThis.Get();
			if (!Current)
			{
				if (Callback) Callback(false);
				return;
			}
			// 世界进度写盘失败时道具已扣、日志仍在，继续走会话内重试直到收敛。
			if (!bWorldSaved)
			{
				Current->SchedulePurificationRetry(UserId, PurificationId, Callback);
				return;
			}
			Current->Server_NotifyGameplayEvent(UserId, RobotTaskEvents::Purify, PurificationId.ToString());
			Current->ApplyWorldTaskProgressToPlayers(TaskId, Progress);
			Current->FinishPurification(UserId, PurificationId, Callback);
		});
}

void UTaskSubsystem::SchedulePurificationRetry(const FUniqueNetIdRepl& UserId, const FName PurificationId,
	const FRobotWriteSaveCallback& Callback)
{
	UWorld* World = GetWorld();
	if (!World || !UserId.IsValid() || PurificationId.IsNone())
	{
		if (Callback) Callback(false);
		return;
	}
	int32& RetryCount = PurificationRetryCounts.FindOrAdd(PurificationId);
	if (RetryCount >= MaxPurificationRetries)
	{
		UE_LOG(LogTemp, Error,
			TEXT("净化事务写盘重试超时，释放锁并保留日志等待登录恢复。PurificationId=%s"),
			*PurificationId.ToString());
		PurificationRetryCounts.Remove(PurificationId);
		PendingPurificationIds.Remove(PurificationId);
		if (Callback) Callback(false);
		return;
	}
	++RetryCount;
	const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
	FTimerHandle RetryHandle;
	// 续接回调随重试保留，确保阶段写盘失败后道具已扣的事务最终收敛。
	World->GetTimerManager().SetTimer(RetryHandle, [WeakThis, UserId, PurificationId, Callback]()
	{
		if (UTaskSubsystem* Current = WeakThis.Get())
		{
			Current->ContinuePurification(UserId, PurificationId, Callback);
		}
		else if (Callback)
		{
			Callback(false);
		}
	}, PurificationRetryIntervalSeconds, false);
}

void UTaskSubsystem::FinishPurification(const FUniqueNetIdRepl& UserId, const FName PurificationId,
	const FRobotWriteSaveCallback& Callback)
{
	UTaskSaveGame* WorldSave = GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl());
	const FPurificationTransactionJournal* Journal = WorldSave
		? WorldSave->PendingPurifications.Find(PurificationId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!WorldSave || !Journal || !Inventory)
	{
		PendingPurificationIds.Remove(PurificationId);
		if (Callback) Callback(false);
		return;
	}
	const FString TransactionId = Journal->TransactionId;
	const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
	Inventory->FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, PurificationId, Callback](const bool bFinalized)
		{
			UTaskSubsystem* Subsystem = WeakThis.Get();
			UTaskSaveGame* Save = Subsystem
				? Subsystem->GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl()) : nullptr;
			if (!Subsystem || !Save)
			{
				// 存档对象缺失时无法继续重试，释放锁避免该净化永久不可用。
				if (Subsystem) Subsystem->PendingPurificationIds.Remove(PurificationId);
				if (Callback) Callback(false);
				return;
			}
			if (!bFinalized)
			{
				Subsystem->SchedulePurificationRetry(UserId, PurificationId, Callback);
				return;
			}
			FPurificationTransactionJournal RemovedJournal;
			Save->PendingPurifications.RemoveAndCopyValue(PurificationId, RemovedJournal);
			Subsystem->PurificationRetryCounts.Remove(PurificationId);
			Subsystem->Server_SaveSaveGame(FUniqueNetIdRepl(), Save,
				[WeakThis, UserId, PurificationId, RemovedJournal, Callback](const bool bCleared)
				{
					UTaskSubsystem* Current = WeakThis.Get();
					if (!Current)
					{
						if (Callback) Callback(false);
						return;
					}
					if (!bCleared)
					{
						// 日志移除未落盘，写回内存日志后续接重试，避免仅内存清除导致重复提交。
						if (UTaskSaveGame* Restore = Current->GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl()))
						{
							Restore->PendingPurifications.Add(PurificationId, RemovedJournal);
						}
						Current->SchedulePurificationRetry(UserId, PurificationId, Callback);
						return;
					}
					Current->PendingPurificationIds.Remove(PurificationId);
					if (Callback) Callback(true);
				});
		});
}

void UTaskSubsystem::RecoverPendingPurifications(const FUniqueNetIdRepl& UserId)
{
	UTaskSaveGame* WorldSave = GetSaveGame<UTaskSaveGame>(FUniqueNetIdRepl());
	if (!WorldSave || !UserId.IsValid()) return;
	TArray<FName> PurificationIds;
	for (const TPair<FName, FPurificationTransactionJournal>& Pair : WorldSave->PendingPurifications)
	{
		if (RobotPlayerIdentity::Matches(Pair.Value.UserId, UserId))
		{
			PurificationIds.Add(Pair.Key);
		}
	}
	for (const FName PurificationId : PurificationIds)
	{
		ContinuePurification(UserId, PurificationId, FRobotWriteSaveCallback());
	}
}

UBaseTaskComponent* UTaskSubsystem::FindTaskComponent(const FUniqueNetIdRepl& UserId,
	const FName ComponentKey) const
{
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	if (!PlayerState || ComponentKey.IsNone()) return nullptr;
	TInlineComponentArray<UBaseTaskComponent*> Components(PlayerState);
	for (UBaseTaskComponent* Component : Components)
	{
		if (IsValid(Component) && Component->TaskConfigKey == ComponentKey) return Component;
	}
	return nullptr;
}

bool UTaskSubsystem::BeginItemConsumption(UBaseTaskComponent* Component, const FString& TaskId,
	const FString& ItemId, const int64 Count, const int32 ProgressDelta)
{
	ARobotPlayerState* PlayerState = Component ? Cast<ARobotPlayerState>(Component->GetOwner()) : nullptr;
	const FMainTaskConfig* Config = Component ? Component->FindTaskConfig(TaskId) : nullptr;
	FTaskProgress* CurrentProgress = Component ? Component->TaskProgressMap.Find(TaskId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance() ? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid()
		|| !Config || !CurrentProgress || CurrentProgress->State != ETaskState::Progressing
		|| ItemId.IsEmpty() || Count <= 0 || ProgressDelta <= 0 || !Inventory
		|| !Inventory->IsInventoryLoaded(PlayerState->GetUniqueId())
		|| !Component->HasRequiredItem(ItemId, Count))
	{
		return false;
	}

	const int32 EffectiveTarget = GetEffectiveTaskTarget(*Config);
	if (EffectiveTarget <= 0 || CurrentProgress->Progress >= EffectiveTarget) return false;
	FTaskProgress TargetProgress = *CurrentProgress;
	TargetProgress.Progress = ProgressDelta > EffectiveTarget - TargetProgress.Progress
		? EffectiveTarget : TargetProgress.Progress + ProgressDelta;
	if (TargetProgress.Progress >= EffectiveTarget)
	{
		TargetProgress.State = Config->Rewards.IsEmpty() ? ETaskState::Completed : ETaskState::PreCompleted;
	}

	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const FString TransactionId = FString::Printf(TEXT("TaskConsume|%s|%s|%s|%d"),
		*RobotPlayerIdentity::MakeKey(UserId), *Component->TaskConfigKey.ToString(), *TaskId,
		CurrentProgress->CreatedDay);
	if (Component->PendingItemConsumptions.Contains(TransactionId)) return false;
	UTaskSaveGame* SaveGame = GetSaveGame<UTaskSaveGame>(UserId);
	if (!SaveGame) return false;
	if (SaveGame->PendingItemConsumptions.Contains(TransactionId))
	{
		Component->PendingItemConsumptions.Add(TransactionId);
		ContinueItemConsumption(UserId, TransactionId);
		return true;
	}

	FTaskItemConsumptionJournal Journal;
	Journal.TransactionId = TransactionId;
	Journal.ComponentKey = Component->TaskConfigKey;
	Journal.TaskId = TaskId;
	Journal.ItemId = ItemId;
	Journal.Count = Count;
	Journal.PreviousProgress = *CurrentProgress;
	Journal.TargetProgress = TargetProgress;
	Journal.OriginalItems = Inventory->GetItemDatas(UserId);
	SaveGame->PendingItemConsumptions.Add(TransactionId, Journal);
	Component->PendingItemConsumptions.Add(TransactionId);
	const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
	const FName ComponentKey = Component->TaskConfigKey;
	ServerSaveGame(UserId, [WeakThis, UserId, TransactionId, ComponentKey](const bool bPrepared)
	{
		UTaskSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		if (!bPrepared)
		{
			if (UTaskSaveGame* Save = Subsystem->GetSaveGame<UTaskSaveGame>(UserId))
				Save->PendingItemConsumptions.Remove(TransactionId);
			if (UBaseTaskComponent* Current = Subsystem->FindTaskComponent(UserId, ComponentKey))
				Current->PendingItemConsumptions.Remove(TransactionId);
			return;
		}
		Subsystem->ContinueItemConsumption(UserId, TransactionId);
	});
	return true;
}

void UTaskSubsystem::ContinueItemConsumption(const FUniqueNetIdRepl& UserId, const FString& TransactionId)
{
	UTaskSaveGame* SaveGame = GetSaveGame<UTaskSaveGame>(UserId);
	FTaskItemConsumptionJournal* Journal = SaveGame ? SaveGame->PendingItemConsumptions.Find(TransactionId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance() ? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	UBaseTaskComponent* Component = Journal ? FindTaskComponent(UserId, Journal->ComponentKey) : nullptr;
	if (!Journal || !Inventory || !Component) return;
	Component->PendingItemConsumptions.Add(TransactionId);

	const FTaskProgress* CurrentProgress = Component->TaskProgressMap.Find(Journal->TaskId);
	const bool bTargetApplied = CurrentProgress
		&& CurrentProgress->Progress == Journal->TargetProgress.Progress
		&& CurrentProgress->State == Journal->TargetProgress.State
		&& CurrentProgress->CreatedDay == Journal->TargetProgress.CreatedDay;
	const bool bStillAtSource = CurrentProgress
		&& CurrentProgress->Progress == Journal->PreviousProgress.Progress
		&& CurrentProgress->State == Journal->PreviousProgress.State
		&& CurrentProgress->CreatedDay == Journal->PreviousProgress.CreatedDay;
	const bool bInventoryApplied = Inventory->HasAppliedInventoryTransaction(UserId, TransactionId);

	if (!bTargetApplied && !bStillAtSource)
	{
		if (bInventoryApplied)
		{
			const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
			Inventory->RollbackInventoryBatchTransaction(UserId, TransactionId, Journal->OriginalItems,
				[WeakThis, UserId, TransactionId](const bool bRolledBack)
				{
					if (UTaskSubsystem* Subsystem = WeakThis.Get(); Subsystem && bRolledBack)
						Subsystem->FinishItemConsumption(UserId, TransactionId, false);
				});
		}
		else FinishItemConsumption(UserId, TransactionId, false);
		return;
	}

	if (!bInventoryApplied && !bTargetApplied)
	{
		FItemData Change;
		Change.Slot = INDEX_NONE;
		Change.ItemId = Journal->ItemId;
		Change.Count = -Journal->Count;
		Change.Value = Inventory->GetTotalValue(Journal->ItemId);
		TArray<FItemData> Changes;
		Changes.Add(Change);
		const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
		Inventory->ApplyInventoryBatchTransaction(UserId, TransactionId, Changes,
			[WeakThis, UserId, TransactionId](const bool bApplied)
			{
				if (UTaskSubsystem* Subsystem = WeakThis.Get())
				{
					if (bApplied) Subsystem->ContinueItemConsumption(UserId, TransactionId);
					else Subsystem->FinishItemConsumption(UserId, TransactionId, false);
				}
			});
		return;
	}

	if (!bTargetApplied)
	{
		const FTaskProgress PreviousProgress = Journal->PreviousProgress;
		Component->ApplyTransactionProgress(Journal->TargetProgress);
		const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
		const TWeakObjectPtr<UBaseTaskComponent> WeakComponent(Component);
		SaveTaskComponent(Component, [WeakThis, WeakComponent, UserId, TransactionId, PreviousProgress](const bool bSaved)
		{
			UTaskSubsystem* Subsystem = WeakThis.Get();
			UBaseTaskComponent* Current = WeakComponent.Get();
			if (!Subsystem || !Current) return;
			if (!bSaved)
			{
				Current->ApplyTransactionProgress(PreviousProgress);
				if (UTaskSaveGame* Save = Subsystem->GetSaveGame<UTaskSaveGame>(UserId))
				{
					FTaskProgressCollection& Collection = Save->ProgressByComponent.FindOrAdd(Current->TaskConfigKey);
					Current->TaskProgressMap.GenerateValueArray(Collection.Progresses);
					Collection.LastResetDay = GetCurrentTaskDay(Subsystem);
					if (const FTaskItemConsumptionJournal* Pending = Save->PendingItemConsumptions.Find(TransactionId))
					{
						if (UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()
							? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr)
						{
							CurrentInventory->RollbackInventoryBatchTransaction(UserId, TransactionId,
								Pending->OriginalItems, [WeakThis, UserId, TransactionId](const bool bRolledBack)
								{
									if (UTaskSubsystem* Inner = WeakThis.Get(); Inner && bRolledBack)
										Inner->FinishItemConsumption(UserId, TransactionId, false);
								});
						}
					}
				}
				return;
			}
			Subsystem->ContinueItemConsumption(UserId, TransactionId);
		});
		return;
	}

	FinishItemConsumption(UserId, TransactionId, true);
}

void UTaskSubsystem::FinishItemConsumption(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const bool bCommitted)
{
	UTaskSaveGame* SaveGame = GetSaveGame<UTaskSaveGame>(UserId);
	if (!SaveGame) return;
	const FTaskItemConsumptionJournal Journal = SaveGame->PendingItemConsumptions.FindRef(TransactionId);
	SaveGame->PendingItemConsumptions.Remove(TransactionId);
	UBaseTaskComponent* Component = FindTaskComponent(UserId, Journal.ComponentKey);
	const TWeakObjectPtr<UBaseTaskComponent> WeakComponent(Component);
	const TWeakObjectPtr<UTaskSubsystem> WeakThis(this);
	ServerSaveGame(UserId, [WeakThis, WeakComponent, UserId, TransactionId, Journal, bCommitted](const bool bCleaned)
	{
		UBaseTaskComponent* Current = WeakComponent.Get();
		if (!bCleaned)
		{
			if (UTaskSubsystem* Subsystem = WeakThis.Get())
			{
				if (UTaskSaveGame* Save = Subsystem->GetSaveGame<UTaskSaveGame>(UserId))
					Save->PendingItemConsumptions.Add(TransactionId, Journal);
			}
			return;
		}
		const auto CompleteCommit = [WeakComponent, TransactionId, Journal, bCommitted](const bool)
		{
			UBaseTaskComponent* Component = WeakComponent.Get();
			if (!Component) return;
			Component->PendingItemConsumptions.Remove(TransactionId);
			if (bCommitted && Journal.TargetProgress.State == ETaskState::Completed)
			{
				if (const FMainTaskConfig* Config = Component->FindTaskConfig(Journal.TaskId))
					Component->NotifyTaskCompleted(*Config);
			}
		};
		if (bCommitted)
		{
			UTaskSubsystem* Subsystem = WeakThis.Get();
			UInventorySubsystem* Inventory = Subsystem && Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
			if (Inventory && Inventory->HasAppliedInventoryTransaction(UserId, TransactionId))
			{
				Inventory->FinalizeInventoryTransaction(UserId, TransactionId, CompleteCommit);
				return;
			}
		}
		CompleteCommit(true);
	});
}

void UTaskSubsystem::RecoverPendingItemConsumptions(const FUniqueNetIdRepl& UserId)
{
	UTaskSaveGame* SaveGame = GetSaveGame<UTaskSaveGame>(UserId);
	if (!SaveGame) return;
	TArray<FString> TransactionIds;
	SaveGame->PendingItemConsumptions.GetKeys(TransactionIds);
	for (const FString& TransactionId : TransactionIds)
	{
		ContinueItemConsumption(UserId, TransactionId);
	}
}

void UTaskSubsystem::SaveTaskComponent(UBaseTaskComponent* Component, const FRobotWriteSaveCallback& Callback)
{
	ARobotPlayerState* PlayerState = Component ? Cast<ARobotPlayerState>(Component->GetOwner()) : nullptr;
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid() || Component->TaskConfigKey.IsNone())
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (UTaskSaveGame* SaveGame = GetSaveGame<UTaskSaveGame>(PlayerState->GetUniqueId()))
	{
		FTaskProgressCollection& Collection = SaveGame->ProgressByComponent.FindOrAdd(Component->TaskConfigKey);
		Component->TaskProgressMap.GenerateValueArray(Collection.Progresses);
		Collection.LastResetDay = GetCurrentTaskDay(this);
		if (Callback)
		{
			ServerSaveGame(PlayerState->GetUniqueId(), Callback);
		}
		else
		{
			ServerSaveGame(PlayerState->GetUniqueId());
		}
		return;
	}
	if (Callback)
	{
		Callback(false);
	}
}

void UTaskSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(TaskSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UTaskSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UTaskSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerPlayerReady.AddDynamic(this, &UTaskSubsystem::OnServerPlayerReady);
}

void UTaskSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	EnsureWorldTasksLoaded();
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded, UBaseSaveGame* SaveGame)
	{
		const bool bValidSave = bSucceeded && Cast<UTaskSaveGame>(SaveGame) != nullptr;
		if (bValidSave)
		{
			Init(UserId);
		}
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerLoad(UserId, TaskSaveParticipant, bValidSave);
		}
	});
}

void UTaskSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	ServerSaveGame(UserId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, TaskSaveParticipant, bSucceeded);
		}
	});
}

void UTaskSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	EnsureDailyResetTimer();
	if (bLoadSucceeded)
	{
		Init(UserId);
		RecoverPendingItemConsumptions(UserId);
		RecoverPendingPurifications(UserId);
		if (UCurrencySubsystem* Currency = GetGameInstance()->GetSubsystem<UCurrencySubsystem>())
		{
			Server_NotifyGameplayEvent(UserId, RobotTaskEvents::Currency,
				FString::Printf(TEXT("%lld"), Currency->GetCurrency(UserId)));
		}
	}
}

void UTaskSubsystem::EnsureDailyResetTimer()
{
	if (UWorld* World = GetWorld(); World && !World->GetTimerManager().IsTimerActive(DailyResetTimer))
	{
		World->GetTimerManager().SetTimer(DailyResetTimer, this, &UTaskSubsystem::RunDailyResetCheck, 60.0f, true);
	}
}

void UTaskSubsystem::RunDailyResetCheck()
{
	if (!GetWorld() || !GetWorld()->GetGameState())
	{
		return;
	}
	const int32 CurrentDay = GetCurrentTaskDay(this);
	for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(Candidate);
		if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid())
		{
			continue;
		}
		TInlineComponentArray<UBaseTaskComponent*> Components(PlayerState);
		for (UBaseTaskComponent* Component : Components)
		{
			int32 ResetCount = 0;
			if (Component && Component->Server_ResetDailyTasks(CurrentDay, ResetCount) && ResetCount > 0)
			{
				SaveTaskComponent(Component);
			}
		}
	}
}
