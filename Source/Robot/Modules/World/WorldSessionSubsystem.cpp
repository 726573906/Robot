#include "WorldSessionSubsystem.h"

#include "CommonUserTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "Misc/NetworkVersion.h"
#include "OnlineSubsystem.h"
#include "Robot/Modules/CharacterProfile/CharacterProfileSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Prompt/RobotPromptSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/World/WorldRegistrySubsystem.h"
#include "TimerManager.h"

namespace
{
	/** 回滚写必须带回调，否则注册记录残留时没有任何日志或提示。 */
	FRobotWriteSaveCallback MakeWorldRollbackCallback(const FString& WorldId)
	{
		return [WorldId](const bool bSucceeded)
		{
			if (!bSucceeded)
			{
				UE_LOG(LogTemp, Error, TEXT("世界注册记录回滚失败，WorldId=%s；该记录可能残留，请检查存档服务。"), *WorldId);
			}
		};
	}
}

void UWorldSessionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// 显式初始化依赖，确保世界注册表、角色档案和世界上下文先于会话模块可用。
	UWorldRegistrySubsystem* Registry = Collection.InitializeDependency<UWorldRegistrySubsystem>();
	Registry->OnWorldRegistryLoaded.AddDynamic(this, &UWorldSessionSubsystem::HandleRegistryLoaded);
	UCharacterProfileSubsystem* CharacterProfile = Collection.InitializeDependency<UCharacterProfileSubsystem>();
	CharacterProfile->OnCharacterCreated.AddDynamic(
		this, &UWorldSessionSubsystem::HandleCharacterCreated);
	CharacterProfile->OnCharacterProfileLoaded.AddDynamic(
		this, &UWorldSessionSubsystem::HandleCharacterProfileLoaded);
	Collection.InitializeDependency<UWorldContextSubsystem>();
	OnWorldListLoaded.AddDynamic(this, &UWorldSessionSubsystem::HandleWorldListPrompt);
	OnWorldCreateFinished.AddDynamic(this, &UWorldSessionSubsystem::HandleWorldOperationPrompt);
	OnWorldJoinFinished.AddDynamic(this, &UWorldSessionSubsystem::HandleWorldOperationPrompt);
	if (UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>())
	{
		CreateSessionCompleteHandle = CommonSession->OnCreateSessionCompleteEvent.AddUObject(
			this, &UWorldSessionSubsystem::HandleCreateSessionComplete);
		JoinSessionCompleteHandle = CommonSession->OnJoinSessionCompleteEvent.AddUObject(
			this, &UWorldSessionSubsystem::HandleJoinSessionComplete);
		PreClientTravelHandle = CommonSession->OnPreClientTravelEvent.AddUObject(
			this, &UWorldSessionSubsystem::HandlePreClientTravel);
	}
}

void UWorldSessionSubsystem::Deinitialize()
{
	ResetLocalSessionState();
	OnWorldListLoaded.RemoveDynamic(this, &UWorldSessionSubsystem::HandleWorldListPrompt);
	OnWorldCreateFinished.RemoveDynamic(this, &UWorldSessionSubsystem::HandleWorldOperationPrompt);
	OnWorldJoinFinished.RemoveDynamic(this, &UWorldSessionSubsystem::HandleWorldOperationPrompt);
	if (UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>())
	{
		Registry->OnWorldRegistryLoaded.RemoveAll(this);
	}
	if (UCharacterProfileSubsystem* CharacterProfile = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>())
	{
		CharacterProfile->OnCharacterCreated.RemoveAll(this);
		CharacterProfile->OnCharacterProfileLoaded.RemoveAll(this);
	}
	if (UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>())
	{
		CommonSession->OnCreateSessionCompleteEvent.Remove(CreateSessionCompleteHandle);
		CommonSession->OnJoinSessionCompleteEvent.Remove(JoinSessionCompleteHandle);
		CommonSession->OnPreClientTravelEvent.Remove(PreClientTravelHandle);
	}
	Super::Deinitialize();
}

void UWorldSessionSubsystem::HandleWorldListPrompt(const bool bSucceeded, const FText& Message)
{
	if (bSucceeded || Message.IsEmpty())
	{
		return;
	}
	if (URobotPromptSubsystem* PromptSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<URobotPromptSubsystem>() : nullptr)
	{
		PromptSubsystem->ShowPrompt(TEXT("World.ListLoadFailed"), Message);
	}
}

void UWorldSessionSubsystem::HandleWorldOperationPrompt(const ERobotWorldOperationResult Result,
	const FText& Message)
{
	if (Message.IsEmpty())
	{
		return;
	}
	if (URobotPromptSubsystem* PromptSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<URobotPromptSubsystem>() : nullptr)
	{
		PromptSubsystem->ShowPrompt(
			Result == ERobotWorldOperationResult::Success
				? FName(TEXT("World.OperationSucceeded")) : FName(TEXT("World.OperationFailed")),
			Message,
			Result == ERobotWorldOperationResult::Success
				? ERobotPromptSeverity::Success : ERobotPromptSeverity::Error);
	}
}

void UWorldSessionSubsystem::ResetLocalSessionState()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(CreateTimeoutHandle);
		World->GetTimerManager().ClearTimer(JoinTimeoutHandle);
		World->GetTimerManager().ClearTimer(SearchTimeoutHandle);
	}
	// 返回主菜单时同时清理当前世界与冻结的存档命名空间，避免下次创建串档。
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UWorldContextSubsystem* Context = GameInstance->GetSubsystem<UWorldContextSubsystem>())
		{
			Context->ClearCurrentWorld();
		}
	}
	if (bPendingCreateRegistrationRollback && PendingCreateWorld.IsSet())
	{
		// 返回主菜单时若新世界只完成了注册阶段，删除该半成品记录。
		if (UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>())
		{
			const FString WorldId = PendingCreateWorld->WorldId;
			Registry->Server_RemoveWorld(WorldId, MakeWorldRollbackCallback(WorldId));
		}
	}
	ActiveSearchRequest = nullptr;
	SearchResults.Reset();
	OnlineWorlds.Reset();
	MergedWorldItems.Reset();
	PendingCharacterJoin = nullptr;
	PendingCreateWorld.Reset();
	PendingJoinWorld.Reset();
	PendingHostingPlayer.Reset();
	bCreateInProgress = false;
	bPendingCreateRegistrationRollback = false;
	bJoinInProgress = false;
	bRegistryLoadFinished = false;
	bRegistryLoadSucceeded = false;
	bSearchFinished = false;
	bSearchSucceeded = false;
}

void UWorldSessionSubsystem::Req_LoadWorldList()
{
	if (ActiveSearchRequest)
	{
		return;
	}
	bRegistryLoadFinished = false;
	bRegistryLoadSucceeded = false;
	bSearchFinished = false;
	bSearchSucceeded = false;
	if (UCharacterProfileSubsystem* Profile = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>(); Profile && Profile->GetLocalProfileState() != ERobotCharacterProfileState::Ready && Profile->GetLocalProfileState() != ERobotCharacterProfileState::Loading)
	{
		Profile->Req_LoadCharacterProfile();
	}
	if (UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>())
	{
		Registry->Req_LoadWorldRegistry();
	}
	else
	{
		bRegistryLoadFinished = true;
	}
	StartOnlineSearch();
}

void UWorldSessionSubsystem::HandleRegistryLoaded(const bool bSucceeded)
{
	bRegistryLoadFinished = true;
	bRegistryLoadSucceeded = bSucceeded;
	TryFinishWorldListLoad();
}

void UWorldSessionSubsystem::StartOnlineSearch()
{
	ULocalPlayer* LocalPlayer = GetGameInstance()->GetFirstGamePlayer();
	UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
	if (!LocalPlayer || !LocalPlayer->PlayerController || !CommonSession)
	{
		bSearchFinished = true;
		TryFinishWorldListLoad();
		return;
	}
	UCommonSession_SearchSessionRequest* Request = CommonSession->CreateOnlineSearchSessionRequest();
	if (!Request)
	{
		bSearchFinished = true;
		TryFinishWorldListLoad();
		return;
	}
	Request->OnlineMode = ECommonSessionOnlineMode::Online;
	Request->bUseLobbies = true;
	Request->OnSearchFinished.AddUObject(this, &UWorldSessionSubsystem::HandleFindSessionsComplete);
	ActiveSearchRequest = Request;
	CommonSession->FindSessions(LocalPlayer->PlayerController, Request);
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(SearchTimeoutHandle, this,
			&UWorldSessionSubsystem::HandleSearchTimeout, SearchTimeoutSeconds, false);
	}
}

void UWorldSessionSubsystem::HandleFindSessionsComplete(const bool bSucceeded, const FText& ErrorMessage)
{
	if (!ActiveSearchRequest)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(SearchTimeoutHandle);
	}
	OnlineWorlds.Reset();
	SearchResults.Reset();
	if (bSucceeded)
	{
		for (UCommonSession_SearchResult* SearchResult : ActiveSearchRequest->Results)
		{
			if (!SearchResult) continue;
			FString WorldId;
			FString WorldName;
			FString CreatorUserKey;
			FString CreatorPlayerAccountId;
			FString SessionName;
			FString MapId;
			FString IsPublic;
			FString BuildVersion;
			bool bHasWorldId = false;
			bool bHasWorldName = false;
			bool bHasCreatorUserKey = false;
			bool bHasCreatorPlayerAccountId = false;
			bool bHasSessionName = false;
			bool bHasMapId = false;
			bool bHasPublic = false;
			bool bHasBuildVersion = false;
			SearchResult->GetStringSetting(GetWorldIdSetting(), WorldId, bHasWorldId);
			SearchResult->GetStringSetting(GetWorldNameSetting(), WorldName, bHasWorldName);
			SearchResult->GetStringSetting(GetCreatorUserKeySetting(), CreatorUserKey, bHasCreatorUserKey);
			SearchResult->GetStringSetting(GetCreatorPlayerAccountIdSetting(), CreatorPlayerAccountId, bHasCreatorPlayerAccountId);
			SearchResult->GetStringSetting(GetSessionNameSetting(), SessionName, bHasSessionName);
			SearchResult->GetStringSetting(GetMapIdSetting(), MapId, bHasMapId);
			SearchResult->GetStringSetting(GetPublicSetting(), IsPublic, bHasPublic);
			SearchResult->GetStringSetting(GetBuildVersionSetting(), BuildVersion, bHasBuildVersion);
			// 在线列表只接受本版本定义的完整绑定字段，不兼容缺少字段的旧会话。
			FGuid ParsedWorldId;
			if (!bHasWorldId || !FGuid::Parse(WorldId, ParsedWorldId)
				|| !bHasWorldName || !bHasCreatorUserKey || !bHasSessionName || !bHasMapId
				|| !bHasBuildVersion || BuildVersion != GetCurrentBuildVersion()
				|| !bHasPublic || IsPublic != TEXT("1"))
			{
				continue;
			}
			// 会话名称必须与世界名称逐字一致，且两者都必须已经是规范化名称。
			const FString RawWorldName = FGenericPlatformHttp::UrlDecode(WorldName);
			const FString RawSessionName = FGenericPlatformHttp::UrlDecode(SessionName);
			const FString DecodedWorldName = SanitizeWorldName(RawWorldName);
			if (DecodedWorldName.IsEmpty() || RawWorldName != DecodedWorldName
				|| RawSessionName != DecodedWorldName)
			{
				continue;
			}
			FRobotWorldInfo Info;
			Info.WorldId = WorldId;
			Info.WorldName = DecodedWorldName;
			Info.CreatorUserKey = FGenericPlatformHttp::UrlDecode(CreatorUserKey);
			Info.CreatorPlayerAccountId = bHasCreatorPlayerAccountId
				? FGenericPlatformHttp::UrlDecode(CreatorPlayerAccountId) : FString();
			Info.MapId = bHasMapId ? FPrimaryAssetId::FromString(MapId) : FPrimaryAssetId();
			Info.MaxPlayerCount = FMath::Max(1, SearchResult->GetMaxPublicConnections());
			Info.OpenPlayerCount = FMath::Max(0, SearchResult->GetNumOpenPublicConnections());
			Info.bOnline = true;
			Info.bPublic = true;
			Info.OnlineMode = ActiveSearchRequest->OnlineMode;
			Info.bUseLobbies = ActiveSearchRequest->bUseLobbies;
			if (!Info.WorldName.IsEmpty() && Info.CreatorUserKey.Len() <= 256
				&& (Info.CreatorUserKey.StartsWith(TEXT("V1:"))
					|| Info.CreatorUserKey.StartsWith(TEXT("V2:")))
				&& (Info.CreatorPlayerAccountId.IsEmpty()
					|| RobotPlayerIdentity::IsValidServerPlayerId(Info.CreatorPlayerAccountId))
				&& Info.MapId.IsValid())
			{
				OnlineWorlds.Add(Info);
				SearchResults.Add(SearchResult);
			}
		}
	}
	else if (!ErrorMessage.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("世界服务器列表读取失败：%s"), *ErrorMessage.ToString());
	}
	ActiveSearchRequest = nullptr;
	bSearchFinished = true;
	bSearchSucceeded = bSucceeded;
	TryFinishWorldListLoad();
}

void UWorldSessionSubsystem::HandleSearchTimeout()
{
	if (!ActiveSearchRequest) return;
	ActiveSearchRequest = nullptr;
	OnlineWorlds.Reset();
	SearchResults.Reset();
	bSearchFinished = true;
	bSearchSucceeded = false;
	TryFinishWorldListLoad();
}

void UWorldSessionSubsystem::TryFinishWorldListLoad()
{
	if (!bRegistryLoadFinished || !bSearchFinished)
	{
		return;
	}
	RebuildMergedWorldList();
	const bool bSucceeded = bRegistryLoadSucceeded || bSearchSucceeded;
	OnWorldListLoaded.Broadcast(bSucceeded,
		FText::FromString(bSucceeded ? TEXT("世界列表读取完成。") : TEXT("世界列表读取失败。")));
}

void UWorldSessionSubsystem::RebuildMergedWorldList()
{
	MergedWorldItems.Reset();
	// 注册表提供离线世界基线；在线搜索只允许覆盖绑定信息完全一致的同一 WorldId。
	TMap<FString, FRobotWorldInfo> Merged;
	if (const UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>())
	{
		for (FRobotWorldInfo Info : Registry->GetRegisteredWorlds())
		{
			Info.bOnline = false;
			Info.OpenPlayerCount = 0;
			Merged.Add(Info.WorldId, Info);
		}
	}
	for (int32 Index = 0; Index < OnlineWorlds.Num(); ++Index)
	{
		FRobotWorldInfo Online = OnlineWorlds[Index];
		if (const FRobotWorldInfo* Registered = Merged.Find(Online.WorldId))
		{
			if (Registered->WorldName != Online.WorldName || Registered->MapId != Online.MapId
				|| Registered->MaxPlayerCount != Online.MaxPlayerCount
				|| Registered->CreatorUserKey != Online.CreatorUserKey
				|| (!Registered->CreatorPlayerAccountId.IsEmpty()
					&& Registered->CreatorPlayerAccountId != Online.CreatorPlayerAccountId))
			{
				UE_LOG(LogTemp, Warning,
					TEXT("忽略与世界注册信息不一致的绑定会话：WorldId=%s"),
					*Online.WorldId);
				continue;
			}
			Online.CreatedAtUnixSeconds = Registered->CreatedAtUnixSeconds;
		}
		Merged.Add(Online.WorldId, Online);
	}
	for (const TPair<FString, FRobotWorldInfo>& Pair : Merged)
	{
		URobotWorldInfoItem* Item = NewObject<URobotWorldInfoItem>(this);
		Item->WorldInfo = Pair.Value;
		const int32 OnlineIndex = OnlineWorlds.IndexOfByPredicate([&Pair](const FRobotWorldInfo& Online) { return Online.WorldId == Pair.Key; });
		if (Pair.Value.bOnline && SearchResults.IsValidIndex(OnlineIndex))
		{
			Item->SearchResult = SearchResults[OnlineIndex];
		}
		MergedWorldItems.Add(Item);
	}
	MergedWorldItems.Sort([](const URobotWorldInfoItem& Left,
		const URobotWorldInfoItem& Right)
	{
		if (Left.WorldInfo.bOnline != Right.WorldInfo.bOnline)
		{
			return Left.WorldInfo.bOnline;
		}
		return Left.WorldInfo.WorldName < Right.WorldInfo.WorldName;
	});
}

void UWorldSessionSubsystem::GetWorldList(TArray<URobotWorldInfoItem*>& OutWorlds)
{
	OutWorlds.Reset();
	for (URobotWorldInfoItem* Item : MergedWorldItems)
	{
		OutWorlds.Add(Item);
	}
}

bool UWorldSessionSubsystem::CheckCharacterGate(FOnRobotWorldOperationFinished& ResultEvent) const
{
	const UCharacterProfileSubsystem* Profile = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>();
	if (!Profile || Profile->GetLocalProfileState() != ERobotCharacterProfileState::Ready)
	{
		ResultEvent.Broadcast(ERobotWorldOperationResult::CharacterProfileNotLoaded,
			FText::FromString(TEXT("请先读取角色档案。")));
		return false;
	}
	if (!Profile->HasLocalCharacter())
	{
		ResultEvent.Broadcast(ERobotWorldOperationResult::CharacterRequired,
			FText::FromString(TEXT("创建角色并保存成功后才能进入世界。")));
		return false;
	}
	return true;
}

void UWorldSessionSubsystem::Req_CreateWorldSession(APlayerController* HostingPlayer, const FString& WorldName, const int32 MaxPlayerCount, const FPrimaryAssetId MapId, const bool bPublic)
{
	if (!CheckCharacterGate(OnWorldCreateFinished)) return;
	UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>();
	UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
	if (!Registry || !Registry->IsLoaded())
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::RegistryNotReady,
			FText::FromString(TEXT("服务世界注册表尚未读取完成。")));
		return;
	}
	if (bCreateInProgress || bJoinInProgress)
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::Busy,
			FText::FromString(TEXT("已有世界操作正在进行。")));
		return;
	}
	FRobotWorldInfo Info;
	Info.WorldId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	Info.WorldName = SanitizeWorldName(WorldName);
	Info.CreatorUserKey = HostingPlayer && HostingPlayer->PlayerState
		? RobotPlayerIdentity::MakeKey(HostingPlayer->PlayerState->GetUniqueId()) : FString();
	if (const ARobotPlayerState* HostingState = HostingPlayer
		? Cast<ARobotPlayerState>(HostingPlayer->PlayerState) : nullptr)
	{
		Info.CreatorPlayerAccountId = HostingState->GetPlayerAccountId();
	}
	Info.MapId = MapId;
	Info.MaxPlayerCount = FMath::Clamp(MaxPlayerCount, 1, 128);
	Info.bPublic = bPublic;
	Info.CreatedAtUnixSeconds = FDateTime::UtcNow().ToUnixTimestamp();
	if (!CommonSession || !HostingPlayer || !HostingPlayer->IsLocalController()
		|| Info.CreatorUserKey.IsEmpty()
		|| Info.WorldName.IsEmpty() || !Info.MapId.IsValid())
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("世界名称、地图或本地玩家无效。")));
		return;
	}
	// 创建事务第一阶段：生成唯一世界信息并持久化注册记录。
	bCreateInProgress = true;
	PendingCreateWorld = Info;
	PendingHostingPlayer = HostingPlayer;
	bPendingCreateRegistrationRollback = false;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(CreateTimeoutHandle, this,
			&UWorldSessionSubsystem::HandleCreateTimeout, CreateTimeoutSeconds, false);
	}
	const TWeakObjectPtr<UWorldSessionSubsystem> WeakThis(this);
	Registry->Server_UpsertWorld(Info, [WeakThis, Info](const bool bSaved)
	{
		UWorldSessionSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem)
		{
			return;
		}
		UWorldRegistrySubsystem* CurrentRegistry = Subsystem->GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>();
		if (!Subsystem->bCreateInProgress || !Subsystem->PendingCreateWorld.IsSet()
			|| Subsystem->PendingCreateWorld->WorldId != Info.WorldId)
		{
			if (bSaved && CurrentRegistry)
			{
				CurrentRegistry->Server_RemoveWorld(Info.WorldId, MakeWorldRollbackCallback(Info.WorldId));
			}
			return;
		}
		if (!bSaved)
		{
			Subsystem->bCreateInProgress = false;
			Subsystem->PendingCreateWorld.Reset();
			Subsystem->PendingHostingPlayer.Reset();
			if (UWorld* World = Subsystem->GetWorld())
			{
				World->GetTimerManager().ClearTimer(Subsystem->CreateTimeoutHandle);
			}
			Subsystem->OnWorldCreateFinished.Broadcast(
				ERobotWorldOperationResult::RegistrySaveFailed,
				FText::FromString(TEXT("世界注册表保存失败，未创建在线世界。")));
			return;
		}
		// 创建事务第二阶段：注册记录落盘后，用同一 WorldId 和名称创建在线会话。
		Subsystem->bPendingCreateRegistrationRollback = true;
		APlayerController* PendingHost = Subsystem->PendingHostingPlayer.Get();
		UCommonSessionSubsystem* CurrentSession = Subsystem->GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
		UCommonSession_HostSessionRequest* Request = Subsystem->BuildCreateRequest(Info);
		if (!PendingHost || !CurrentSession || !Request)
		{
			Subsystem->bCreateInProgress = false;
			Subsystem->bPendingCreateRegistrationRollback = false;
			Subsystem->PendingCreateWorld.Reset();
			Subsystem->PendingHostingPlayer.Reset();
			if (UWorld* World = Subsystem->GetWorld())
			{
				World->GetTimerManager().ClearTimer(Subsystem->CreateTimeoutHandle);
			}
			if (CurrentRegistry)
			{
				CurrentRegistry->Server_RemoveWorld(Info.WorldId, MakeWorldRollbackCallback(Info.WorldId));
			}
			Subsystem->OnWorldCreateFinished.Broadcast(
				ERobotWorldOperationResult::InvalidRequest,
				FText::FromString(TEXT("在线世界请求在登记后失效，已回滚注册记录。")));
			return;
		}
		UWorldContextSubsystem* Context = Subsystem->GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();
		if (!Context || !Context->SetCurrentWorld(Info))
		{
			Subsystem->bCreateInProgress = false;
			Subsystem->bPendingCreateRegistrationRollback = false;
			Subsystem->PendingCreateWorld.Reset();
			Subsystem->PendingHostingPlayer.Reset();
			if (UWorld* World = Subsystem->GetWorld())
			{
				World->GetTimerManager().ClearTimer(Subsystem->CreateTimeoutHandle);
			}
			if (CurrentRegistry)
			{
				CurrentRegistry->Server_RemoveWorld(Info.WorldId, MakeWorldRollbackCallback(Info.WorldId));
			}
			Subsystem->OnWorldCreateFinished.Broadcast(
				ERobotWorldOperationResult::InvalidRequest,
				FText::FromString(TEXT("当前世界上下文无法切换，已回滚注册记录。")));
			return;
		}
		CurrentSession->HostSession(PendingHost, Request);
	});
}

void UWorldSessionSubsystem::Req_OpenWorld(APlayerController* HostingPlayer, URobotWorldInfoItem* WorldItem)
{
	if (!CheckCharacterGate(OnWorldCreateFinished)) return;
	UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>();
	UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
	if (!Registry || !Registry->IsLoaded())
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::RegistryNotReady,
			FText::FromString(TEXT("服务世界注册表尚未读取完成。")));
		return;
	}
	if (bCreateInProgress || bJoinInProgress)
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::Busy,
			FText::FromString(TEXT("已有世界操作正在进行。")));
		return;
	}
	if (!WorldItem || WorldItem->WorldInfo.bOnline || !HostingPlayer
		|| !HostingPlayer->IsLocalController() || !CommonSession)
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("只能重新开启注册表中的离线世界。")));
		return;
	}
	const TArray<FRobotWorldInfo> RegisteredWorlds = Registry->GetRegisteredWorlds();
	const FRobotWorldInfo* RegisteredWorld = RegisteredWorlds.FindByPredicate([WorldItem](const FRobotWorldInfo& Candidate) { return Candidate.WorldId == WorldItem->WorldInfo.WorldId; });
	if (!RegisteredWorld)
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("该世界不在本机服务注册表中。")));
		return;
	}
	UCommonSession_HostSessionRequest* Request = BuildCreateRequest(*RegisteredWorld);
	if (!Request)
	{
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("无法创建世界会话请求。")));
		return;
	}
	// 重新开启不是新建世界，因此失败时保留原注册记录和原 WorldId 存档。
	bCreateInProgress = true;
	bPendingCreateRegistrationRollback = false;
	PendingCreateWorld = *RegisteredWorld;
	PendingHostingPlayer = HostingPlayer;
	UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();
	if (!Context || !Context->SetCurrentWorld(*RegisteredWorld))
	{
		bCreateInProgress = false;
		PendingCreateWorld.Reset();
		PendingHostingPlayer.Reset();
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("当前世界上下文无法切换。")));
		return;
	}
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(CreateTimeoutHandle, this,
			&UWorldSessionSubsystem::HandleCreateTimeout, CreateTimeoutSeconds, false);
	}
	CommonSession->HostSession(HostingPlayer, Request);
}

UCommonSession_HostSessionRequest* UWorldSessionSubsystem::BuildCreateRequest(FRobotWorldInfo WorldInfo)
{
	UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
	UCommonSession_HostSessionRequest* Request = CommonSession ? CommonSession->CreateOnlineHostSessionRequest() : nullptr;
	if (!Request) return nullptr;
	Request->OnlineMode = WorldInfo.OnlineMode;
	Request->bUseLobbies = WorldInfo.bUseLobbies;
	Request->MapID = WorldInfo.MapId;
	Request->ModeNameForAdvertisement = TEXT("RobotWorld");
	Request->MaxPlayerCount = WorldInfo.MaxPlayerCount;
	// WorldId 负责稳定绑定，WorldName/SessionName 由同一个规范名称同时写入。
	Request->ExtraArgs.Add(GetWorldIdSetting().ToString(), WorldInfo.WorldId);
	Request->ExtraArgs.Add(GetWorldNameSetting().ToString(),
		FGenericPlatformHttp::UrlEncode(WorldInfo.WorldName));
	Request->ExtraArgs.Add(GetCreatorUserKeySetting().ToString(),
		FGenericPlatformHttp::UrlEncode(WorldInfo.CreatorUserKey));
	Request->ExtraArgs.Add(GetCreatorPlayerAccountIdSetting().ToString(),
		FGenericPlatformHttp::UrlEncode(WorldInfo.CreatorPlayerAccountId));
	// NAME_GameSession 只是 OSS 的本地句柄；对外会话名称始终由世界名称派生。
	Request->ExtraArgs.Add(GetSessionNameSetting().ToString(),
		FGenericPlatformHttp::UrlEncode(WorldInfo.WorldName));
	Request->ExtraArgs.Add(GetMapIdSetting().ToString(), WorldInfo.MapId.ToString());
	Request->ExtraArgs.Add(GetMaxPlayersSetting().ToString(),
		LexToString(WorldInfo.MaxPlayerCount));
	Request->ExtraArgs.Add(GetPublicSetting().ToString(), WorldInfo.bPublic ? TEXT("1") : TEXT("0"));
	Request->ExtraArgs.Add(GetBuildVersionSetting().ToString(), GetCurrentBuildVersion());
	return Request;
}

void UWorldSessionSubsystem::HandleCreateSessionComplete(const FOnlineResultInformation& Result)
{
	if (!bCreateInProgress || !PendingCreateWorld.IsSet()) return;
	bCreateInProgress = false;
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(CreateTimeoutHandle);
	if (!Result.bWasSuccessful)
	{
		// 新世界会话创建失败时回滚新注册记录；重新开启旧世界时不删除原记录。
		const FString WorldId = PendingCreateWorld->WorldId;
		const bool bRollbackRegistration = bPendingCreateRegistrationRollback;
		if (UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>())
		{
			Context->ClearCurrentWorld();
		}
		PendingCreateWorld.Reset();
		PendingHostingPlayer.Reset();
		bPendingCreateRegistrationRollback = false;
		if (bRollbackRegistration)
		{
			if (UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>())
			{
				Registry->Server_RemoveWorld(WorldId, MakeWorldRollbackCallback(WorldId));
			}
		}
		OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::OnlineError, Result.ErrorText);
		return;
	}
	const FRobotWorldInfo CreatedWorld = PendingCreateWorld.GetValue();
	if (IOnlineSubsystem* OnlineSubsystem = IOnlineSubsystem::Get())
	{
		// 在线服务创建完成后再应用公开发现和加入策略。
		const IOnlineSessionPtr Sessions = OnlineSubsystem->GetSessionInterface();
		if (Sessions.IsValid())
		{
			if (FOnlineSessionSettings* Settings = Sessions->GetSessionSettings(NAME_GameSession))
			{
				Settings->bShouldAdvertise = CreatedWorld.bPublic;
				Settings->bAllowJoinInProgress = CreatedWorld.bPublic;
				Settings->bAllowJoinViaPresence = CreatedWorld.bPublic;
				Sessions->UpdateSession(NAME_GameSession, *Settings, true);
			}
		}
	}
	PendingCreateWorld.Reset();
	PendingHostingPlayer.Reset();
	bPendingCreateRegistrationRollback = false;
	OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::Success,
		FText::FromString(TEXT("世界及同名绑定会话创建成功。")));
}

void UWorldSessionSubsystem::HandleCreateTimeout()
{
	if (!bCreateInProgress) return;
	const FString WorldId = PendingCreateWorld.IsSet() ? PendingCreateWorld->WorldId : FString();
	const bool bRemoveRegisteredWorld = bPendingCreateRegistrationRollback;
	bCreateInProgress = false;
	bPendingCreateRegistrationRollback = false;
	PendingCreateWorld.Reset();
	PendingHostingPlayer.Reset();
	if (bRemoveRegisteredWorld)
	{
		if (UWorldRegistrySubsystem* Registry = GetGameInstance()->GetSubsystem<UWorldRegistrySubsystem>())
		{
			Registry->Server_RemoveWorld(WorldId, MakeWorldRollbackCallback(WorldId));
		}
	}
	if (UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>())
	{
		CommonSession->CleanUpSessions();
	}
	if (UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>())
	{
		Context->ClearCurrentWorld();
	}
	OnWorldCreateFinished.Broadcast(ERobotWorldOperationResult::Timeout,
		FText::FromString(TEXT("创建世界超时。")));
}

void UWorldSessionSubsystem::Req_JoinWorld(URobotWorldInfoItem* WorldItem)
{
	if (!WorldItem || !WorldItem->SearchResult || !WorldItem->WorldInfo.bOnline)
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("该世界当前不在线。")));
		return;
	}
	const UCharacterProfileSubsystem* Profile = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>();
	if (!Profile || Profile->GetLocalProfileState() != ERobotCharacterProfileState::Ready
		|| !Profile->HasLocalCharacter())
	{
		// 保存用户原本选中的目标，创角或档案读取成功后无需再次点击加入。
		PendingCharacterJoin = WorldItem;
	}
	if (!CheckCharacterGate(OnWorldJoinFinished)) return;
	PendingCharacterJoin = nullptr;
	if (bCreateInProgress || bJoinInProgress)
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::Busy,
			FText::FromString(TEXT("已有世界操作正在进行。")));
		return;
	}
	if (WorldItem->WorldInfo.OpenPlayerCount <= 0)
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::Full,
			FText::FromString(TEXT("该世界人数已满。")));
		return;
	}
	ULocalPlayer* LocalPlayer = GetGameInstance()->GetFirstGamePlayer();
	UCommonSessionSubsystem* CommonSession = GetGameInstance()->GetSubsystem<UCommonSessionSubsystem>();
	if (!LocalPlayer || !LocalPlayer->PlayerController || !CommonSession)
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("在线会话服务不可用。")));
		return;
	}
	UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();
	if (!Context || !Context->SetCurrentWorld(WorldItem->WorldInfo))
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("当前世界上下文无法切换。")));
		return;
	}
	bJoinInProgress = true;
	PendingJoinWorld = WorldItem->WorldInfo;
	CommonSession->JoinSession(LocalPlayer->PlayerController, WorldItem->SearchResult);
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(JoinTimeoutHandle, this,
			&UWorldSessionSubsystem::HandleJoinTimeout, JoinTimeoutSeconds, false);
	}
}

void UWorldSessionSubsystem::HandleCharacterCreated(const bool bSucceeded, const FRobotCharacterProfile&, const FText&)
{
	if (!bSucceeded || !PendingCharacterJoin)
	{
		return;
	}
	URobotWorldInfoItem* WorldItem = PendingCharacterJoin;
	PendingCharacterJoin = nullptr;
	Req_JoinWorld(WorldItem);
}

void UWorldSessionSubsystem::HandleCharacterProfileLoaded(const bool bSucceeded, const bool bHasCharacter, const FRobotCharacterProfile&)
{
	if (!bSucceeded || !bHasCharacter || !PendingCharacterJoin)
	{
		return;
	}
	URobotWorldInfoItem* WorldItem = PendingCharacterJoin;
	PendingCharacterJoin = nullptr;
	Req_JoinWorld(WorldItem);
}

void UWorldSessionSubsystem::Req_JoinInvitedWorld(UCommonSession_SearchResult* SearchResult)
{
	if (!SearchResult)
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("邀请中的世界无效。")));
		return;
	}
	FString WorldId;
	FString WorldName;
	FString CreatorUserKey;
	FString CreatorPlayerAccountId;
	FString SessionName;
	FString MapId;
	FString IsPublic;
	FString BuildVersion;
	bool bHasWorldId = false;
	bool bHasWorldName = false;
	bool bHasCreatorUserKey = false;
	bool bHasCreatorPlayerAccountId = false;
	bool bHasSessionName = false;
	bool bHasMapId = false;
	bool bHasPublic = false;
	bool bHasBuildVersion = false;
	SearchResult->GetStringSetting(GetWorldIdSetting(), WorldId, bHasWorldId);
	SearchResult->GetStringSetting(GetWorldNameSetting(), WorldName, bHasWorldName);
	SearchResult->GetStringSetting(GetCreatorUserKeySetting(), CreatorUserKey, bHasCreatorUserKey);
	SearchResult->GetStringSetting(GetCreatorPlayerAccountIdSetting(), CreatorPlayerAccountId, bHasCreatorPlayerAccountId);
	SearchResult->GetStringSetting(GetSessionNameSetting(), SessionName, bHasSessionName);
	SearchResult->GetStringSetting(GetMapIdSetting(), MapId, bHasMapId);
	SearchResult->GetStringSetting(GetPublicSetting(), IsPublic, bHasPublic);
	SearchResult->GetStringSetting(GetBuildVersionSetting(), BuildVersion, bHasBuildVersion);
	FGuid ParsedWorldId;
	if (!bHasWorldId || !FGuid::Parse(WorldId, ParsedWorldId) || !bHasWorldName || !bHasCreatorUserKey
		|| !bHasSessionName
		|| !bHasMapId || !bHasPublic || (IsPublic != TEXT("0") && IsPublic != TEXT("1"))
		|| !bHasBuildVersion || BuildVersion != GetCurrentBuildVersion())
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("邀请世界缺少有效注册信息或版本不兼容。")));
		return;
	}
	URobotWorldInfoItem* Item = NewObject<URobotWorldInfoItem>(this);
	Item->SearchResult = SearchResult;
	Item->WorldInfo.WorldId = WorldId;
	const FString RawWorldName = FGenericPlatformHttp::UrlDecode(WorldName);
	const FString RawSessionName = FGenericPlatformHttp::UrlDecode(SessionName);
	Item->WorldInfo.WorldName = SanitizeWorldName(RawWorldName);
	Item->WorldInfo.CreatorUserKey = FGenericPlatformHttp::UrlDecode(CreatorUserKey);
	Item->WorldInfo.CreatorPlayerAccountId = bHasCreatorPlayerAccountId
		? FGenericPlatformHttp::UrlDecode(CreatorPlayerAccountId) : FString();
	if (RawWorldName != Item->WorldInfo.WorldName
		|| RawSessionName != Item->WorldInfo.WorldName)
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("邀请会话与绑定世界的名称不一致。")));
		return;
	}
	Item->WorldInfo.MapId = FPrimaryAssetId::FromString(MapId);
	if (Item->WorldInfo.WorldName.IsEmpty() || Item->WorldInfo.CreatorUserKey.Len() > 256
		|| (!Item->WorldInfo.CreatorUserKey.StartsWith(TEXT("V1:"))
			&& !Item->WorldInfo.CreatorUserKey.StartsWith(TEXT("V2:")))
		|| (!Item->WorldInfo.CreatorPlayerAccountId.IsEmpty()
			&& !RobotPlayerIdentity::IsValidServerPlayerId(Item->WorldInfo.CreatorPlayerAccountId))
		|| !Item->WorldInfo.MapId.IsValid())
	{
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::InvalidRequest,
			FText::FromString(TEXT("邀请世界的名称或地图无效。")));
		return;
	}
	Item->WorldInfo.MaxPlayerCount = FMath::Max(1, SearchResult->GetMaxPublicConnections());
	Item->WorldInfo.OpenPlayerCount = FMath::Max(0, SearchResult->GetNumOpenPublicConnections());
	Item->WorldInfo.bOnline = true;
	Item->WorldInfo.bPublic = IsPublic == TEXT("1");
	Req_JoinWorld(Item);
}

void UWorldSessionSubsystem::HandleJoinSessionComplete(const FOnlineResultInformation& Result)
{
	if (!bJoinInProgress) return;
	bJoinInProgress = false;
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(JoinTimeoutHandle);
	if (!Result.bWasSuccessful)
	{
		PendingJoinWorld.Reset();
		if (UGameInstance* GameInstance = GetGameInstance())
		{
			if (UWorldContextSubsystem* Context = GameInstance->GetSubsystem<UWorldContextSubsystem>())
			{
				Context->ClearCurrentWorld();
			}
		}
		OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::OnlineError, Result.ErrorText);
		return;
	}
	PendingJoinWorld.Reset();
	OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::Success,
		FText::FromString(TEXT("正在进入世界。")));
}

void UWorldSessionSubsystem::HandleJoinTimeout()
{
	if (!bJoinInProgress) return;
	bJoinInProgress = false;
	PendingJoinWorld.Reset();
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UWorldContextSubsystem* Context = GameInstance->GetSubsystem<UWorldContextSubsystem>())
		{
			Context->ClearCurrentWorld();
		}
	}
	OnWorldJoinFinished.Broadcast(ERobotWorldOperationResult::Timeout,
		FText::FromString(TEXT("加入世界超时。")));
}

void UWorldSessionSubsystem::HandlePreClientTravel(FString& URL)
{
	const UCharacterProfileSubsystem* Profile = GetGameInstance()->GetSubsystem<UCharacterProfileSubsystem>();
	const UWorldContextSubsystem* Context = GetGameInstance()->GetSubsystem<UWorldContextSubsystem>();
	if (!Profile || !Profile->HasLocalCharacter() || !Context) return;
	const FRobotCharacterProfile Character = Profile->GetLocalCharacterProfile();
	const FString WorldId = Context->GetCurrentWorld().WorldId;
	if (WorldId.IsEmpty()) return;
	// 只传递进入世界所需的最小身份信息；服务器仍会从自己的存档复核角色。
	URL += FString::Printf(TEXT("?WorldId=%s?CreatorUserKey=%s?CreatorPlayerAccountId=%s?CharacterName=%s"),
		*FGenericPlatformHttp::UrlEncode(WorldId),
		*FGenericPlatformHttp::UrlEncode(Context->GetCurrentWorld().CreatorUserKey),
		*FGenericPlatformHttp::UrlEncode(Context->GetCurrentWorld().CreatorPlayerAccountId),
		*FGenericPlatformHttp::UrlEncode(Character.CharacterName.ToString()));
}

FString UWorldSessionSubsystem::SanitizeWorldName(const FString& WorldName)
{
	FString Result = WorldName.TrimStartAndEnd().Left(64);
	for (TCHAR& Character : Result)
	{
		if (FChar::IsControl(Character) || Character == TEXT('?') || Character == TEXT('&')
			|| Character == TEXT('#') || Character == TEXT('='))
		{
			Character = TEXT('_');
		}
	}
	return Result;
}

FString UWorldSessionSubsystem::GetCurrentBuildVersion()
{
	return LexToString(FNetworkVersion::GetLocalNetworkVersion());
}
