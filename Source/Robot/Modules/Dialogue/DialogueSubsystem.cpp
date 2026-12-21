#include "DialogueSubsystem.h"

#include "DialogueActionExecutor.h"
#include "DialogueAsset.h"
#include "DialogueConditionEvaluator.h"
#include "DialogueSaveGame.h"
#include "DialogueSettings.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"

namespace
{
	const FName DialogueSaveParticipant(TEXT("Dialogue"));
}

void UDialogueSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ConditionEvaluator = NewObject<UDialogueConditionEvaluator>(this);
	ActionExecutor = NewObject<UDialogueActionExecutor>(this);
	BuildRegistry();
	BindServer(Collection);
}

void UDialogueSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
	}
	ActiveSessions.Reset();
	DialogueRegistry.Reset();
	ConditionEvaluator = nullptr;
	ActionExecutor = nullptr;
	Super::Deinitialize();
}

FString UDialogueSubsystem::GetSlotName() const
{
	return TEXT("Player.Dialogue");
}

TSubclassOf<UBaseSaveGame> UDialogueSubsystem::GetSaveGameClass()
{
	return UDialogueSaveGame::StaticClass();
}

void UDialogueSubsystem::BuildRegistry()
{
	DialogueRegistry.Reset();
	const UDialogueSettings* Settings = UDialogueSettings::Get();
	if (!Settings) return;
	for (const TSoftObjectPtr<UDialogueAsset>& AssetReference : Settings->DialogueAssets)
	{
		UDialogueAsset* Asset = AssetReference.LoadSynchronous();
		FString Error;
		if (!Asset || !Asset->ValidateConfiguration(Error))
		{
			UE_LOG(LogTemp, Error, TEXT("忽略无效对话资产：%s Error=%s"),
				*AssetReference.ToString(), *Error);
			continue;
		}
		if (DialogueRegistry.Contains(Asset->DialogueId))
		{
			UE_LOG(LogTemp, Error, TEXT("忽略重复对话 ID：%s"), *Asset->DialogueId.ToString());
			continue;
		}
		DialogueRegistry.Add(Asset->DialogueId, Asset);
	}

	const auto HasMissingPrerequisite = [this](const FDialogueConditionSet& Conditions)
	{
		for (const FName Id : Conditions.RequiredCompletedDialogueIds)
		{
			const TObjectPtr<UDialogueAsset>* RequiredAsset = DialogueRegistry.Find(Id);
			if (!RequiredAsset || !*RequiredAsset || !(*RequiredAsset)->bShouldSave) return true;
		}
		for (const FName Id : Conditions.RequiredTriggeredDialogueIds)
		{
			const TObjectPtr<UDialogueAsset>* RequiredAsset = DialogueRegistry.Find(Id);
			if (!RequiredAsset || !*RequiredAsset || !(*RequiredAsset)->bShouldSave) return true;
		}
		return false;
	};
	bool bRemovedInvalidReference = false;
	do
	{
		bRemovedInvalidReference = false;
		TArray<FName> InvalidDialogueIds;
		for (const TPair<FName, TObjectPtr<UDialogueAsset>>& Pair : DialogueRegistry)
		{
			const UDialogueAsset* Asset = Pair.Value;
			bool bInvalid = !Asset || HasMissingPrerequisite(Asset->TriggerConditions);
			if (Asset && !bInvalid)
			{
				for (const FDialogueNodeDefinition& Node : Asset->Nodes)
				{
					for (const FDialogueOptionDefinition& Option : Node.Options)
					{
						if (HasMissingPrerequisite(Option.Conditions))
						{
							bInvalid = true;
							break;
						}
					}
					if (bInvalid) break;
				}
			}
			if (bInvalid) InvalidDialogueIds.Add(Pair.Key);
		}
		for (const FName DialogueId : InvalidDialogueIds)
		{
			UE_LOG(LogTemp, Error, TEXT("忽略引用未注册或不保存前置对话的资产：%s"),
				*DialogueId.ToString());
			DialogueRegistry.Remove(DialogueId);
			bRemovedInvalidReference = true;
		}
	}
	while (bRemovedInvalidReference);

	// 只接受能够从“无前置对话”逐层解锁的触发依赖，剔除循环依赖及依赖该循环的资产。
	TSet<FName> ResolvableDialogueIds;
	bool bAddedResolvableDialogue = false;
	do
	{
		bAddedResolvableDialogue = false;
		for (const TPair<FName, TObjectPtr<UDialogueAsset>>& Pair : DialogueRegistry)
		{
			if (ResolvableDialogueIds.Contains(Pair.Key) || !Pair.Value) continue;
			bool bAllPrerequisitesResolvable = true;
			for (const FName Id : Pair.Value->TriggerConditions.RequiredCompletedDialogueIds)
			{
				if (!ResolvableDialogueIds.Contains(Id))
				{
					bAllPrerequisitesResolvable = false;
					break;
				}
			}
			if (bAllPrerequisitesResolvable)
			{
				for (const FName Id : Pair.Value->TriggerConditions.RequiredTriggeredDialogueIds)
				{
					if (!ResolvableDialogueIds.Contains(Id))
					{
						bAllPrerequisitesResolvable = false;
						break;
					}
				}
			}
			if (bAllPrerequisitesResolvable)
			{
				ResolvableDialogueIds.Add(Pair.Key);
				bAddedResolvableDialogue = true;
			}
		}
	}
	while (bAddedResolvableDialogue);

	if (ResolvableDialogueIds.Num() != DialogueRegistry.Num())
	{
		TArray<FName> UnresolvableDialogueIds;
		for (const TPair<FName, TObjectPtr<UDialogueAsset>>& Pair : DialogueRegistry)
		{
			if (!ResolvableDialogueIds.Contains(Pair.Key)) UnresolvableDialogueIds.Add(Pair.Key);
		}
		for (const FName DialogueId : UnresolvableDialogueIds)
		{
			UE_LOG(LogTemp, Error, TEXT("忽略存在循环或不可解锁触发依赖的对话资产：%s"),
				*DialogueId.ToString());
			DialogueRegistry.Remove(DialogueId);
		}
	}
}

void UDialogueSubsystem::EnsureSaveGame(ARobotPlayerState* PlayerState,
	const TFunction<void(UDialogueSaveGame*)>& Callback)
{
	if (!PlayerState || !PlayerState->GetUniqueId().IsValid())
	{
		if (Callback) Callback(nullptr);
		return;
	}

	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	if (UDialogueSaveGame* SaveGame = GetSaveGame<UDialogueSaveGame>(UserId))
	{
		if (Callback) Callback(SaveGame);
		return;
	}

	const TWeakObjectPtr<UDialogueSubsystem> WeakThis(this);
	Server_LoadSaveGame(UserId,
		[WeakThis, UserId, Callback](const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* LoadedSaveGame)
		{
			UDialogueSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				if (Callback) Callback(nullptr);
				return;
			}
			if (!bSucceeded)
			{
				// 没有历史文件时从空的个人存档开始；损坏文件先隔离，不会被空档覆盖。
				Subsystem->EnsureSaveGameAfterLoad(UserId, bSucceeded, bSaveNotFound);
			}
			if (Callback) Callback(Subsystem->GetSaveGame<UDialogueSaveGame>(UserId));
		});
}

const UDialogueAsset* UDialogueSubsystem::FindDialogue(const FName DialogueId) const
{
	return DialogueRegistry.FindRef(DialogueId);
}

void UDialogueSubsystem::Server_GetAvailableDialogueIds(ARobotPlayerState* PlayerState,
	const FName GroupId, TArray<FName>& OutDialogueIds) const
{
	OutDialogueIds.Reset();
	if (!PlayerState || !PlayerState->HasAuthority() || GroupId.IsNone()) return;
	for (const TPair<FName, TObjectPtr<UDialogueAsset>>& Pair : DialogueRegistry)
	{
		if (Pair.Value && Pair.Value->GroupId == GroupId && CanStartDialogue(PlayerState, Pair.Value))
		{
			OutDialogueIds.Add(Pair.Key);
		}
	}
	OutDialogueIds.Sort([this](const FName Left, const FName Right)
	{
		const UDialogueAsset* LeftAsset = FindDialogue(Left);
		const UDialogueAsset* RightAsset = FindDialogue(Right);
		if (LeftAsset && RightAsset && LeftAsset->Priority != RightAsset->Priority)
		{
			return LeftAsset->Priority > RightAsset->Priority;
		}
		return Left.ToString() < Right.ToString();
	});
}

const UDialogueAsset* UDialogueSubsystem::SelectDialogueForGroup(ARobotPlayerState* PlayerState,
	const FName GroupId) const
{
	TArray<FName> AvailableIds;
	Server_GetAvailableDialogueIds(PlayerState, GroupId, AvailableIds);
	if (AvailableIds.IsEmpty()) return nullptr;
	const UDialogueAsset* First = FindDialogue(AvailableIds[0]);
	const UDialogueSettings* Settings = UDialogueSettings::Get();
	const EDialogueGroupSelectionMode Mode = Settings
		? Settings->GroupSelectionModes.FindRef(GroupId) : EDialogueGroupSelectionMode::HighestPriority;
	if (!First || Mode != EDialogueGroupSelectionMode::WeightedRandomAmongHighestPriority)
	{
		return First;
	}

	TArray<const UDialogueAsset*> HighestPriorityAssets;
	double TotalWeight = 0.0;
	for (const FName Id : AvailableIds)
	{
		const UDialogueAsset* Candidate = FindDialogue(Id);
		if (!Candidate || Candidate->Priority != First->Priority) break;
		HighestPriorityAssets.Add(Candidate);
		TotalWeight += Candidate->SelectionWeight;
	}
	if (HighestPriorityAssets.Num() <= 1 || TotalWeight <= 0.0) return First;
	double Pick = FMath::FRandRange(0.0, TotalWeight);
	for (const UDialogueAsset* Candidate : HighestPriorityAssets)
	{
		Pick -= Candidate->SelectionWeight;
		if (Pick <= 0.0) return Candidate;
	}
	return HighestPriorityAssets.Last();
}

bool UDialogueSubsystem::CanStartDialogue(ARobotPlayerState* PlayerState,
	const UDialogueAsset* Asset) const
{
	if (!PlayerState || !PlayerState->HasAuthority() || !Asset || !ConditionEvaluator
		|| !PlayerState->GetUniqueId().IsValid()
		|| !PlayerState->CanPerformGameplayActions()) return false;
	const UDialogueSaveGame* SaveGame = const_cast<UDialogueSubsystem*>(this)
		->GetSaveGame<UDialogueSaveGame>(PlayerState->GetUniqueId());
	if (!SaveGame || !ConditionEvaluator->Evaluate(Asset->TriggerConditions, PlayerState, SaveGame))
	{
		return false;
	}
	return Asset->bRepeatable || !SaveGame->IsCompleted(Asset->DialogueId);
}

void UDialogueSubsystem::Server_StartByGroup(ARobotPlayerState* PlayerState, const FName GroupId,
	const FDialogueRequestCallback& Callback)
{
	if (!PlayerState || !PlayerState->HasAuthority() || GroupId.IsNone())
	{
		FinishRequest(Callback, EDialogueRequestResult::NotReady);
		return;
	}

	const TWeakObjectPtr<UDialogueSubsystem> WeakThis(this);
	const TWeakObjectPtr<ARobotPlayerState> WeakPlayer(PlayerState);
	EnsureSaveGame(PlayerState, [WeakThis, WeakPlayer, GroupId, Callback](UDialogueSaveGame* SaveGame)
	{
		UDialogueSubsystem* Subsystem = WeakThis.Get();
		ARobotPlayerState* CurrentPlayer = WeakPlayer.Get();
		if (!Subsystem || !CurrentPlayer || !SaveGame)
		{
			FinishRequest(Callback, EDialogueRequestResult::NotReady);
			return;
		}
		const UDialogueAsset* Asset = Subsystem->SelectDialogueForGroup(CurrentPlayer, GroupId);
		if (!Asset)
		{
			FinishRequest(Callback, EDialogueRequestResult::ConditionsNotMet);
			return;
		}
		Subsystem->Server_StartDialogue(CurrentPlayer, Asset->DialogueId, Callback);
	});
}

void UDialogueSubsystem::Server_StartDialogue(ARobotPlayerState* PlayerState, const FName DialogueId,
	const FDialogueRequestCallback& Callback)
{
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid())
	{
		FinishRequest(Callback, EDialogueRequestResult::NotReady);
		return;
	}
	const UDialogueAsset* Asset = FindDialogue(DialogueId);
	if (!Asset)
	{
		FinishRequest(Callback, EDialogueRequestResult::NotFound);
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(PlayerState->GetUniqueId());
	if (ActiveSessions.Contains(UserKey))
	{
		FinishRequest(Callback, EDialogueRequestResult::Busy);
		return;
	}

	const TWeakObjectPtr<UDialogueSubsystem> WeakThis(this);
	const TWeakObjectPtr<ARobotPlayerState> WeakPlayer(PlayerState);
	EnsureSaveGame(PlayerState, [WeakThis, WeakPlayer, DialogueId, UserKey, Callback](UDialogueSaveGame* SaveGame)
	{
		UDialogueSubsystem* Subsystem = WeakThis.Get();
		ARobotPlayerState* CurrentPlayer = WeakPlayer.Get();
		if (!Subsystem || !CurrentPlayer || !SaveGame)
		{
			FinishRequest(Callback, EDialogueRequestResult::NotReady);
			return;
		}
		const UDialogueAsset* Asset = Subsystem->FindDialogue(DialogueId);
		if (!Asset)
		{
			FinishRequest(Callback, EDialogueRequestResult::NotFound);
			return;
		}
		if (Subsystem->ActiveSessions.Contains(UserKey))
		{
			FinishRequest(Callback, EDialogueRequestResult::Busy);
			return;
		}
		if (!Subsystem->CanStartDialogue(CurrentPlayer, Asset))
		{
			FinishRequest(Callback, EDialogueRequestResult::ConditionsNotMet);
			return;
		}

		FName StartNodeId = Asset->EntryNodeId;
		const FDialogueProgressRecord* Record = SaveGame->DialogueProgress.Find(DialogueId);
		int64 RunSequence = Record ? Record->RunSequence : 0;
		const bool bResumeSavedRun = Asset->bShouldSave && Record && Record->bTriggered
			&& !Record->bCompleted && Asset->FindNode(Record->CurrentNodeId);
		if (bResumeSavedRun)
		{
			StartNodeId = Record->CurrentNodeId;
			RunSequence = FMath::Max<int64>(1, RunSequence);
		}
		else
		{
			if (RunSequence == MAX_int64)
			{
				FinishRequest(Callback, EDialogueRequestResult::InvalidState);
				return;
			}
			++RunSequence;
		}
		FDialogueRuntimeSession& Session = Subsystem->ActiveSessions.Add(UserKey);
		Session.DialogueId = DialogueId;
		Session.CurrentNodeId = NAME_None;
		Session.RunSequence = RunSequence;
		Session.bBusy = false;
		Subsystem->TransitionToNode(CurrentPlayer, Asset, StartNodeId,
			TArray<FResolvedDialogueAction>(), Callback);
	});
}

void UDialogueSubsystem::Server_Advance(ARobotPlayerState* PlayerState,
	const FDialogueRequestCallback& Callback)
{
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->CanPerformGameplayActions()
		|| !PlayerState->GetUniqueId().IsValid())
	{
		FinishRequest(Callback, EDialogueRequestResult::NotReady);
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(PlayerState->GetUniqueId());
	FDialogueRuntimeSession* Session = ActiveSessions.Find(UserKey);
	const UDialogueAsset* Asset = Session ? FindDialogue(Session->DialogueId) : nullptr;
	const FDialogueNodeDefinition* CurrentNode = Asset && Session
		? Asset->FindNode(Session->CurrentNodeId) : nullptr;
	if (!Session || !Asset || !CurrentNode || Session->bBusy || CurrentNode->bEndNode
		|| !CurrentNode->Options.IsEmpty() || CurrentNode->NextNodeId.IsNone())
	{
		FinishRequest(Callback, Session && Session->bBusy
			? EDialogueRequestResult::Busy : EDialogueRequestResult::InvalidState);
		return;
	}
	TransitionToNode(PlayerState, Asset, CurrentNode->NextNodeId,
		TArray<FResolvedDialogueAction>(), Callback);
}

void UDialogueSubsystem::Server_SelectOption(ARobotPlayerState* PlayerState, const FName OptionId,
	const FDialogueRequestCallback& Callback)
{
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->CanPerformGameplayActions()
		|| !PlayerState->GetUniqueId().IsValid() || OptionId.IsNone())
	{
		FinishRequest(Callback, EDialogueRequestResult::InvalidOption);
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(PlayerState->GetUniqueId());
	FDialogueRuntimeSession* Session = ActiveSessions.Find(UserKey);
	const UDialogueAsset* Asset = Session ? FindDialogue(Session->DialogueId) : nullptr;
	const FDialogueNodeDefinition* CurrentNode = Asset && Session
		? Asset->FindNode(Session->CurrentNodeId) : nullptr;
	if (!Session || !Asset || !CurrentNode || Session->bBusy || CurrentNode->bEndNode)
	{
		FinishRequest(Callback, Session && Session->bBusy
			? EDialogueRequestResult::Busy : EDialogueRequestResult::InvalidState);
		return;
	}
	const FDialogueOptionDefinition* Option = CurrentNode->Options.FindByPredicate(
		[OptionId](const FDialogueOptionDefinition& Candidate) { return Candidate.OptionId == OptionId; });
	const UDialogueSaveGame* SaveGame = GetSaveGame<UDialogueSaveGame>(PlayerState->GetUniqueId());
	if (!Option || !SaveGame || !ConditionEvaluator
		|| !ConditionEvaluator->Evaluate(Option->Conditions, PlayerState, SaveGame))
	{
		FinishRequest(Callback, EDialogueRequestResult::InvalidOption);
		return;
	}
	TArray<FResolvedDialogueAction> ResolvedActions;
	AppendResolvedActions(Asset->DialogueId, Session->RunSequence,
		FString::Printf(TEXT("Option:%s:%s"), *CurrentNode->NodeId.ToString(), *OptionId.ToString()),
		Option->Actions, ResolvedActions);
	TransitionToNode(PlayerState, Asset, Option->TargetNodeId, ResolvedActions, Callback);
}

void UDialogueSubsystem::Server_End(ARobotPlayerState* PlayerState,
	const FDialogueRequestCallback& Callback)
{
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid())
	{
		FinishRequest(Callback, EDialogueRequestResult::NotReady);
		return;
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(PlayerState->GetUniqueId());
	const FDialogueRuntimeSession* Session = ActiveSessions.Find(UserKey);
	if (!Session || Session->bBusy)
	{
		FinishRequest(Callback, Session ? EDialogueRequestResult::Busy
			: EDialogueRequestResult::InvalidState);
		return;
	}
	ActiveSessions.Remove(UserKey);
	FinishRequest(Callback, EDialogueRequestResult::Cancelled);
}

FDialogueNodeView UDialogueSubsystem::BuildNodeView(ARobotPlayerState* PlayerState,
	const UDialogueAsset* Asset, const FDialogueNodeDefinition& Node) const
{
	FDialogueNodeView View;
	if (!PlayerState || !Asset) return View;
	View.DialogueId = Asset->DialogueId;
	View.NodeId = Node.NodeId;
	View.SpeakerType = Node.SpeakerType;
	View.SpeakerName = Node.SpeakerName;
	View.Portrait = Node.Portrait;
	View.Content = Node.Content;
	View.AutoAdvanceSeconds = Node.AutoAdvanceSeconds;
	View.bEndNode = Node.bEndNode;
	View.bCanAdvance = !Node.bEndNode && Node.Options.IsEmpty() && !Node.NextNodeId.IsNone();
	const UDialogueSaveGame* SaveGame = const_cast<UDialogueSubsystem*>(this)
		->GetSaveGame<UDialogueSaveGame>(PlayerState->GetUniqueId());
	for (const FDialogueOptionDefinition& Option : Node.Options)
	{
		const bool bAvailable = ConditionEvaluator && SaveGame
			&& ConditionEvaluator->Evaluate(Option.Conditions, PlayerState, SaveGame);
		if (!bAvailable && Option.UnavailableBehavior == EDialogueOptionUnavailableBehavior::Hide) continue;
		FDialogueOptionView& OptionView = View.Options.AddDefaulted_GetRef();
		OptionView.OptionId = Option.OptionId;
		OptionView.Text = Option.Text;
		OptionView.bEnabled = bAvailable;
	}
	return View;
}

void UDialogueSubsystem::TransitionToNode(ARobotPlayerState* PlayerState, const UDialogueAsset* Asset,
	const FName TargetNodeId, const TArray<FResolvedDialogueAction>& SourceActions,
	const FDialogueRequestCallback& Callback)
{
	if (!PlayerState || !Asset || !ActionExecutor || !PlayerState->GetUniqueId().IsValid())
	{
		FinishRequest(Callback, EDialogueRequestResult::NotReady);
		return;
	}
	const FDialogueNodeDefinition* TargetNode = Asset->FindNode(TargetNodeId);
	const FString UserKey = RobotPlayerIdentity::MakeKey(PlayerState->GetUniqueId());
	FDialogueRuntimeSession* Session = ActiveSessions.Find(UserKey);
	UDialogueSaveGame* SaveGame = GetSaveGame<UDialogueSaveGame>(PlayerState->GetUniqueId());
	if (!TargetNode || !Session || Session->DialogueId != Asset->DialogueId || Session->bBusy || !SaveGame)
	{
		FinishRequest(Callback, Session && Session->bBusy
			? EDialogueRequestResult::Busy : EDialogueRequestResult::InvalidState);
		return;
	}

	const FName PreviousNodeId = Session->CurrentNodeId;
	Session->bBusy = true;
	TArray<FResolvedDialogueAction> AllActions = SourceActions;
	AppendResolvedActions(Asset->DialogueId, Session->RunSequence,
		FString::Printf(TEXT("Node:%s"), *TargetNodeId.ToString()), TargetNode->OnEnterActions, AllActions);
	const FDialogueProgressRecord PreviousRecord = SaveGame->DialogueProgress.FindRef(Asset->DialogueId);
	const bool bHadPreviousRecord = SaveGame->DialogueProgress.Contains(Asset->DialogueId);
	const TSet<FString> AlreadyExecuted = PreviousRecord.ExecutedActionKeys;
	const TWeakObjectPtr<UDialogueSubsystem> WeakThis(this);
	const TWeakObjectPtr<ARobotPlayerState> WeakPlayer(PlayerState);
	const TWeakObjectPtr<UDialogueAsset> WeakAsset(const_cast<UDialogueAsset*>(Asset));
	ActionExecutor->Execute(PlayerState, Asset->DialogueId, AllActions, AlreadyExecuted,
		[WeakThis, WeakPlayer, WeakAsset, UserKey, TargetNodeId, PreviousNodeId,
			RunSequence = Session->RunSequence, PreviousRecord,
			bHadPreviousRecord, Callback](const bool bActionsSucceeded, const FString& TransactionId,
				const TArray<FString>& ExecutedKeys)
		{
			UDialogueSubsystem* Subsystem = WeakThis.Get();
			ARobotPlayerState* CurrentPlayer = WeakPlayer.Get();
			const UDialogueAsset* CurrentAsset = WeakAsset.Get();
			if (!Subsystem || !CurrentPlayer || !CurrentAsset)
			{
				UDialogueSubsystem::FinishRequest(Callback, EDialogueRequestResult::NotReady);
				return;
			}
			FDialogueRuntimeSession* CurrentSession = Subsystem->ActiveSessions.Find(UserKey);
			UDialogueSaveGame* CurrentSave = Subsystem->GetSaveGame<UDialogueSaveGame>(CurrentPlayer->GetUniqueId());
			const FDialogueNodeDefinition* CurrentNode = CurrentAsset->FindNode(TargetNodeId);
			if (!CurrentSession || !CurrentSave || !CurrentNode)
			{
				UDialogueSubsystem::FinishRequest(Callback, EDialogueRequestResult::InvalidState);
				return;
			}
			if (!bActionsSucceeded)
			{
				if (PreviousNodeId.IsNone())
				{
					Subsystem->ActiveSessions.Remove(UserKey);
				}
				else
				{
					CurrentSession->bBusy = false;
				}
				UDialogueSubsystem::FinishRequest(Callback, EDialogueRequestResult::InventoryRejected);
				return;
			}

			const bool bMustSave = CurrentAsset->bShouldSave || !ExecutedKeys.IsEmpty();
			if (bMustSave)
			{
				FDialogueProgressRecord& Record = CurrentSave->DialogueProgress.FindOrAdd(CurrentAsset->DialogueId);
				if (Record.RunSequence != RunSequence)
				{
					Record.ExecutedActionKeys.Reset();
				}
				Record.RunSequence = RunSequence;
				if (CurrentAsset->bShouldSave)
				{
					Record.bTriggered = true;
					Record.CurrentNodeId = TargetNodeId;
					Record.bCompleted = CurrentNode->bEndNode;
				}
				for (const FString& Key : ExecutedKeys) Record.ExecutedActionKeys.Add(Key);
				Record.UpdatedAtUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
			}
			CurrentSession->CurrentNodeId = TargetNodeId;
			const FDialogueNodeView View = Subsystem->BuildNodeView(CurrentPlayer, CurrentAsset, *CurrentNode);
			const TArray<FDialogueEndEvent> EndEvents = CurrentNode->bEndNode
				? CurrentNode->EndEvents : TArray<FDialogueEndEvent>();
			const auto CompleteTransition = [WeakThis, WeakPlayer, UserKey, TransactionId, View,
				EndEvents, Callback, bEndNode = CurrentNode->bEndNode](const bool bSaved)
			{
				UDialogueSubsystem* CurrentSubsystem = WeakThis.Get();
				ARobotPlayerState* Player = WeakPlayer.Get();
				if (!CurrentSubsystem || !Player) return;
				if (FDialogueRuntimeSession* Runtime = CurrentSubsystem->ActiveSessions.Find(UserKey))
				{
					Runtime->bBusy = false;
				}
				if (!bSaved)
				{
					UDialogueSubsystem::FinishRequest(Callback, EDialogueRequestResult::SaveFailed);
					return;
				}
				if (!TransactionId.IsEmpty())
				{
					if (UInventorySubsystem* Inventory = Player->GetGameInstance()
						? Player->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr)
					{
						Inventory->FinalizeInventoryTransaction(Player->GetUniqueId(), TransactionId);
					}
				}
				if (bEndNode) CurrentSubsystem->ActiveSessions.Remove(UserKey);
				UDialogueSubsystem::FinishRequest(Callback, bEndNode ? EDialogueRequestResult::Completed
					: EDialogueRequestResult::Succeeded, View, EndEvents);
			};

			if (!bMustSave)
			{
				CompleteTransition(true);
				return;
			}
			Subsystem->Server_SaveSaveGame(CurrentPlayer->GetUniqueId(), CurrentSave,
				[WeakThis, WeakPlayer, UserKey, PreviousNodeId, PreviousRecord, bHadPreviousRecord,
					CurrentDialogueId = CurrentAsset->DialogueId, CompleteTransition](const bool bSaved)
				{
					if (!bSaved)
					{
						if (UDialogueSubsystem* CurrentSubsystem = WeakThis.Get())
						{
							if (ARobotPlayerState* Player = WeakPlayer.Get())
							{
								if (UDialogueSaveGame* Save = CurrentSubsystem->GetSaveGame<UDialogueSaveGame>(Player->GetUniqueId()))
								{
									if (bHadPreviousRecord) Save->DialogueProgress.Add(CurrentDialogueId, PreviousRecord);
									else Save->DialogueProgress.Remove(CurrentDialogueId);
								}
							}
							if (PreviousNodeId.IsNone())
							{
								CurrentSubsystem->ActiveSessions.Remove(UserKey);
							}
							else if (FDialogueRuntimeSession* Runtime = CurrentSubsystem->ActiveSessions.Find(UserKey))
							{
								Runtime->CurrentNodeId = PreviousNodeId;
							}
						}
					}
					CompleteTransition(bSaved);
				});
		});
}

void UDialogueSubsystem::AppendResolvedActions(const FName DialogueId, const int64 RunSequence,
	const FString& Source,
	const TArray<FDialogueItemAction>& Actions, TArray<FResolvedDialogueAction>& OutActions)
{
	for (const FDialogueItemAction& Action : Actions)
	{
		FResolvedDialogueAction& Resolved = OutActions.AddDefaulted_GetRef();
		Resolved.Action = Action;
		Resolved.ExecutionKey = FString::Printf(TEXT("%s|Run:%lld|%s|%s"), *DialogueId.ToString(),
			RunSequence, *Source, *Action.ActionId.ToString());
	}
}

void UDialogueSubsystem::FinishRequest(const FDialogueRequestCallback& Callback,
	const EDialogueRequestResult Result, const FDialogueNodeView& Node,
	const TArray<FDialogueEndEvent>& EndEvents)
{
	if (Callback) Callback(Result, Node, EndEvents);
}

void UDialogueSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	Collection.InitializeDependency<UInventorySubsystem>();
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	if (!Server)
	{
		UE_LOG(LogTemp, Error, TEXT("对话系统无法绑定服务器存档生命周期。"));
		return;
	}
	Server->RegisterSaveParticipant(DialogueSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UDialogueSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UDialogueSubsystem::OnServerQuitGame);
}

void UDialogueSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded,
		const bool bSaveNotFound, UBaseSaveGame* SaveObject)
	{
		if (!bSucceeded)
		{
			EnsureSaveGameAfterLoad(UserId, bSucceeded, bSaveNotFound);
		}
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerLoad(UserId, DialogueSaveParticipant,
				bSucceeded && Cast<UDialogueSaveGame>(SaveObject) != nullptr);
		}
	});
}

void UDialogueSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const TWeakObjectPtr<UDialogueSubsystem> WeakThis(this);
	if (UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->DeferUntilPlayerOffline(UserId, [WeakThis, UserId]()
		{
			if (UDialogueSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->ActiveSessions.Remove(RobotPlayerIdentity::MakeKey(UserId));
			}
		});
	}
	ServerSaveGame(UserId, [WeakThis, UserId](const bool bSucceeded)
	{
		if (UDialogueSubsystem* Subsystem = WeakThis.Get())
		{
			if (UServerSubsystem* Server = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
			{
				Server->CompletePlayerSave(UserId, DialogueSaveParticipant, bSucceeded);
			}
		}
	});
}

