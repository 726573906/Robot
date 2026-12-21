#include "NPCWorldSubsystem.h"

#include "NPCWorldStateComponent.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/ShopNPC/SaveGame/NPCWorldSaveGame.h"

namespace
{
	const FName NPCWorldSaveParticipant(TEXT("NPCWorld"));
}

void UNPCWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UNPCWorldSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerAutoSave.RemoveAll(this);
	}
	RegisteredNPCs.Empty();
	SavingNPCIds.Empty();
	PendingLoadPlayers.Empty();
	bWorldLoadInProgress = false;
	bWorldSaveReady = false;
	bWorldDirty = false;
	Super::Deinitialize();
}

FString UNPCWorldSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid()) return Super::GetSaveOwnerKey(UserId);
	const UGameInstance* GameInstance = GetGameInstance();
	const UWorldContextSubsystem* Session = GameInstance
		? GameInstance->GetSubsystem<UWorldContextSubsystem>() : nullptr;
	const FString WorldNamespace = Session ? Session->GetWorldSaveNamespace() : FString();
	return WorldNamespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *WorldNamespace);
}

ERobotSaveScope UNPCWorldSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString UNPCWorldSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_NPC);
}

TSubclassOf<UBaseSaveGame> UNPCWorldSubsystem::GetSaveGameClass()
{
	return UNPCWorldSaveGame::StaticClass();
}

void UNPCWorldSubsystem::RegisterNPC(UNPCWorldStateComponent* Component)
{
	if (!Component || !Component->GetOwner() || !Component->GetOwner()->HasAuthority()) return;
	const FString& NPCId = Component->GetNPCInstanceId();
	if (NPCId.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("NPC 缺少稳定 NPCInstanceId，拒绝注册：Actor=%s"),
			*GetNameSafe(Component->GetOwner()));
		return;
	}
	if (const TWeakObjectPtr<UNPCWorldStateComponent>* Existing = RegisteredNPCs.Find(NPCId))
	{
		if (Existing->IsValid() && Existing->Get() != Component)
		{
			UE_LOG(LogTemp, Error, TEXT("NPCInstanceId 重复：%s"), *NPCId);
			return;
		}
	}
	RegisteredNPCs.Add(NPCId, Component);
	if (bWorldSaveReady) InitializeNPC(Component);
}

void UNPCWorldSubsystem::UnregisterNPC(UNPCWorldStateComponent* Component)
{
	if (!Component) return;
	const FString& NPCId = Component->GetNPCInstanceId();
	if (const TWeakObjectPtr<UNPCWorldStateComponent>* Existing = RegisteredNPCs.Find(NPCId);
		Existing && Existing->Get() == Component)
	{
		RegisteredNPCs.Remove(NPCId);
	}
}

bool UNPCWorldSubsystem::SaveNPCState(UNPCWorldStateComponent* Component)
{
	UNPCWorldSaveGame* SaveGame = GetSaveGame<UNPCWorldSaveGame>(FUniqueNetIdRepl());
	const FString NPCId = Component ? Component->GetNPCInstanceId() : FString();
	if (!bWorldSaveReady || !SaveGame || !Component || !Component->GetOwner()
		|| NPCId.IsEmpty() || SavingNPCIds.Contains(NPCId))
	{
		return false;
	}
	FNPCWorldSaveData PreviousData;
	const bool bHadPreviousData = SaveGame->NPCStates.RemoveAndCopyValue(NPCId, PreviousData);
	FNPCWorldSaveData& Data = SaveGame->NPCStates.Add(NPCId);
	Data.Transform = Component->GetOwner()->GetActorTransform();
	Data.bActive = Component->IsNPCActive();
	MarkWorldDirty();
	SavingNPCIds.Add(NPCId);
	const TWeakObjectPtr<UNPCWorldSubsystem> WeakThis(this);
	const TWeakObjectPtr<UNPCWorldStateComponent> WeakComponent(Component);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, WeakComponent, NPCId, bHadPreviousData, PreviousData](const bool bSaved)
	{
		UNPCWorldSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem) return;
		Subsystem->SavingNPCIds.Remove(NPCId);
		if (bSaved)
		{
			return;
		}
		if (UNPCWorldSaveGame* CurrentSave =
			Subsystem->GetSaveGame<UNPCWorldSaveGame>(FUniqueNetIdRepl()))
		{
			if (bHadPreviousData) CurrentSave->NPCStates.Add(NPCId, PreviousData);
			else CurrentSave->NPCStates.Remove(NPCId);
		}
		if (bHadPreviousData)
		{
			if (UNPCWorldStateComponent* CurrentComponent = WeakComponent.Get())
			{
				CurrentComponent->Server_ApplySavedState(PreviousData.Transform, PreviousData.bActive);
			}
		}
	});
	return true;
}

void UNPCWorldSubsystem::InitializeNPC(UNPCWorldStateComponent* Component)
{
	UNPCWorldSaveGame* SaveGame = GetSaveGame<UNPCWorldSaveGame>(FUniqueNetIdRepl());
	if (!SaveGame || !Component || !Component->GetOwner()) return;
	const FString& NPCId = Component->GetNPCInstanceId();
	if (const FNPCWorldSaveData* Data = SaveGame->NPCStates.Find(NPCId))
	{
		Component->Server_ApplySavedState(Data->Transform, Data->bActive);
		return;
	}
	FNPCWorldSaveData& NewData = SaveGame->NPCStates.Add(NPCId);
	NewData.Transform = Component->GetOwner()->GetActorTransform();
	NewData.bActive = Component->IsNPCActive();
	MarkWorldDirty();
}

void UNPCWorldSubsystem::InitializeRegisteredNPCs()
{
	for (auto It = RegisteredNPCs.CreateIterator(); It; ++It)
	{
		if (UNPCWorldStateComponent* Component = It.Value().Get()) InitializeNPC(Component);
		else It.RemoveCurrent();
	}
}

void UNPCWorldSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(NPCWorldSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UNPCWorldSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UNPCWorldSubsystem::OnServerQuitGame);
	Server->OnServerAutoSave.AddDynamic(this, &UNPCWorldSubsystem::OnServerAutoSave);
}

void UNPCWorldSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		CompletePendingLoads(true);
		return;
	}
	if (bWorldLoadInProgress) return;
	bWorldLoadInProgress = true;
	Server_LoadSaveGame(FUniqueNetIdRepl(), [this](const bool bSucceeded, UBaseSaveGame* LoadedSave)
	{
		bWorldLoadInProgress = false;
		bWorldSaveReady = bSucceeded && Cast<UNPCWorldSaveGame>(LoadedSave) != nullptr
			&& GetSaveGame<UNPCWorldSaveGame>(FUniqueNetIdRepl()) != nullptr;
		if (bWorldSaveReady) InitializeRegisteredNPCs();
		CompletePendingLoads(bWorldSaveReady);
	});
}

void UNPCWorldSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	const TMap<FString, FUniqueNetIdRepl> Players = MoveTemp(PendingLoadPlayers);
	PendingLoadPlayers.Empty();
	if (!Server) return;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		Server->CompletePlayerLoad(Pair.Value, NPCWorldSaveParticipant, bSucceeded);
	}
}

void UNPCWorldSubsystem::OnServerAutoSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldSaveReady || !bWorldDirty) return;
	if (!HasUncommittedSaveData(UserId)) bWorldDirty = false;
}

void UNPCWorldSubsystem::MarkWorldDirty()
{
	bWorldDirty = true;
	MarkSaveDataChanged(FUniqueNetIdRepl());
}

void UNPCWorldSubsystem::OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded)
{
	if (!UserId.IsValid() && bSucceeded && !HasUncommittedSaveData(UserId)) bWorldDirty = false;
}

void UNPCWorldSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!bWorldDirty)
	{
		if (Server) Server->CompletePlayerSave(UserId, NPCWorldSaveParticipant, true);
		return;
	}
	ServerSaveGame(FUniqueNetIdRepl(), [this, UserId](const bool bSucceeded)
	{
		if (bSucceeded && !HasUncommittedSaveData(FUniqueNetIdRepl())) bWorldDirty = false;
		if (UServerSubsystem* CurrentServer = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
		{
			CurrentServer->CompletePlayerSave(UserId, NPCWorldSaveParticipant, bSucceeded);
		}
	});
}
