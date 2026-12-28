#include "GameMechanismSubsystem.h"

#include "Engine/World.h"
#include "MechanismSaveGame.h"
#include "GameMechanismBase.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogGameMechanismSave, Log, All);

namespace
{
	const FName SaveParticipant(TEXT("GameMechanism"));
	const FString MechanismSlotName(TEXT("GameMechanism"));
}

void UGameMechanismSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UGameMechanismSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerAutoSave.RemoveAll(this);
	}
	RegisteredMechanisms.Empty();
	PendingLoadPlayers.Empty();
	PendingWorldSaveCallbacks.Empty();
	bWorldLoadInProgress = false;
	bWorldSaveReady = false;
	bWorldDirty = false;
	bWorldSaveInFlight = false;
	Super::Deinitialize();
}

void UGameMechanismSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(SaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UGameMechanismSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UGameMechanismSubsystem::OnServerQuitGame);
	Server->OnServerAutoSave.AddDynamic(this, &UGameMechanismSubsystem::OnServerAutoSave);
}

FString UGameMechanismSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid()) return Super::GetSaveOwnerKey(UserId);
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (const UWorldContextSubsystem* Context = GameInstance->GetSubsystem<UWorldContextSubsystem>())
		{
			const FString Namespace = Context->GetWorldSaveNamespace();
			return Namespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *Namespace);
		}
	}
	return FString();
}

ERobotSaveScope UGameMechanismSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString UGameMechanismSubsystem::GetSlotName() const
{
	return MechanismSlotName;
}

TSubclassOf<UBaseSaveGame> UGameMechanismSubsystem::GetSaveGameClass()
{
	return UMechanismSaveGame::StaticClass();
}

void UGameMechanismSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid())
	{
		bWorldSaveReady = GetSaveGame<UMechanismSaveGame>(UserId) != nullptr;
	}
}

void UGameMechanismSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid()) return;
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		CompletePendingLoads(true);
		return;
	}
	if (bWorldLoadInProgress) return;

	bWorldLoadInProgress = true;
	const FUniqueNetIdRepl WorldId;
	const TWeakObjectPtr<UGameMechanismSubsystem> WeakThis(this);
	Server_LoadSaveGame(WorldId, [WeakThis, WorldId](const bool bSucceeded,
		const bool bSaveNotFound, UBaseSaveGame* Loaded)
	{
		if (UGameMechanismSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->bWorldLoadInProgress = false;
			if (!bSucceeded || !Cast<UMechanismSaveGame>(Loaded))
			{
				Subsystem->EnsureSaveGameAfterLoad(WorldId, bSucceeded, bSaveNotFound);
			}
			Subsystem->bWorldSaveReady = Subsystem->GetSaveGame<UMechanismSaveGame>(WorldId) != nullptr;
			if (Subsystem->bWorldSaveReady) Subsystem->InitializeRegisteredMechanisms();
			Subsystem->CompletePendingLoads(Subsystem->bWorldSaveReady);
		}
	});
}

void UGameMechanismSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	if (!bWorldDirty && !bWorldSaveInFlight)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, SaveParticipant, true);
		}
		return;
	}

	const FUniqueNetIdRepl WorldId;
	if (!bWorldSaveReady || !GetSaveGame<UMechanismSaveGame>(WorldId))
	{
		UE_LOG(LogGameMechanismSave, Error, TEXT("机关世界存档未就绪，无法完成玩家退出保存。"));
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, SaveParticipant, false);
		}
		return;
	}

	const TWeakObjectPtr<UGameMechanismSubsystem> WeakThis(this);
	PendingWorldSaveCallbacks.Add([WeakThis, UserId](const bool bSucceeded)
	{
		if (UGameMechanismSubsystem* Subsystem = WeakThis.Get())
		{
			if (UServerSubsystem* Server = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
			{
				Server->CompletePlayerSave(UserId, SaveParticipant, bSucceeded);
			}
		}
	});
	SaveWorldState();
}

void UGameMechanismSubsystem::OnServerAutoSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldSaveReady || !bWorldDirty) return;
	SaveWorldState();
}

void UGameMechanismSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!Server) return;
	const TMap<FString, FUniqueNetIdRepl> Pending = PendingLoadPlayers;
	PendingLoadPlayers.Empty();
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Pending)
	{
		Server->CompletePlayerLoad(Pair.Value, SaveParticipant, bSucceeded);
	}
}

void UGameMechanismSubsystem::RegisterMechanism(AGameMechanismBase* Mechanism)
{
	if (!IsValid(Mechanism) || !Mechanism->HasAuthority() || Mechanism->GetMechanismId().IsEmpty()) return;
	if (const TWeakObjectPtr<AGameMechanismBase>* Existing = RegisteredMechanisms.Find(Mechanism->GetMechanismId()))
	{
		if (Existing->IsValid() && Existing->Get() != Mechanism)
		{
			UE_LOG(LogGameMechanismSave, Error, TEXT("机关 ID 重复，拒绝注册：%s"), *Mechanism->GetMechanismId());
			return;
		}
	}
	RegisteredMechanisms.Add(Mechanism->GetMechanismId(), Mechanism);
	if (bWorldSaveReady) InitializeRegisteredMechanisms();
}

void UGameMechanismSubsystem::UnregisterMechanism(AGameMechanismBase* Mechanism)
{
	if (!Mechanism) return;
	if (const TWeakObjectPtr<AGameMechanismBase>* Existing = RegisteredMechanisms.Find(Mechanism->GetMechanismId()))
	{
		if (!Existing->IsValid() || Existing->Get() == Mechanism)
		{
			RegisteredMechanisms.Remove(Mechanism->GetMechanismId());
		}
	}
}

void UGameMechanismSubsystem::Server_RecordMechanismState(AGameMechanismBase* Mechanism,
	const EGameMechanismState NewState)
{
	if (!bWorldSaveReady || !IsValid(Mechanism) || !Mechanism->HasAuthority()) return;
	const FUniqueNetIdRepl WorldId;
	UMechanismSaveGame* Save = GetSaveGame<UMechanismSaveGame>(WorldId);
	if (!Save || Mechanism->GetMechanismId().IsEmpty()) return;
	Save->MechanismStates.Add(Mechanism->GetMechanismId(), NewState);
	MarkWorldDirty();
}

void UGameMechanismSubsystem::InitializeRegisteredMechanisms()
{
	const FUniqueNetIdRepl WorldId;
	const UMechanismSaveGame* Save = GetSaveGame<UMechanismSaveGame>(WorldId);
	for (const TPair<FString, TWeakObjectPtr<AGameMechanismBase>>& Pair : RegisteredMechanisms)
	{
		if (AGameMechanismBase* Mechanism = Pair.Value.Get())
		{
			const EGameMechanismState* SavedState = Save ? Save->MechanismStates.Find(Pair.Key) : nullptr;
			Mechanism->ApplyLoadedMechanismState(SavedState ? *SavedState : EGameMechanismState::Closed);
		}
	}
}

void UGameMechanismSubsystem::MarkWorldDirty()
{
	bWorldDirty = true;
	MarkSaveDataChanged(FUniqueNetIdRepl());
}

void UGameMechanismSubsystem::SaveWorldState()
{
	if (!bWorldSaveReady || bWorldSaveInFlight) return;
	const FUniqueNetIdRepl WorldId;
	UMechanismSaveGame* Save = GetSaveGame<UMechanismSaveGame>(WorldId);
	if (!Save) return;

	bWorldSaveInFlight = true;
	bWorldDirty = false;
	const TWeakObjectPtr<UGameMechanismSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldId, Save, [WeakThis](const bool bSucceeded)
	{
		if (UGameMechanismSubsystem* Subsystem = WeakThis.Get())
		{
			Subsystem->bWorldSaveInFlight = false;
			if (!bSucceeded)
			{
				UE_LOG(LogGameMechanismSave, Error, TEXT("机关世界存档写入失败；保留内存状态，下一次统一保存继续尝试。"));
				Subsystem->bWorldDirty = true;
			}
			TArray<FRobotWriteSaveCallback> Callbacks = MoveTemp(Subsystem->PendingWorldSaveCallbacks);
			Subsystem->PendingWorldSaveCallbacks.Reset();
			for (FRobotWriteSaveCallback& Callback : Callbacks)
			{
				if (Callback) Callback(bSucceeded);
			}
			if (bSucceeded && Subsystem->bWorldDirty)
			{
				Subsystem->SaveWorldState();
			}
		}
	});
}

void UGameMechanismSubsystem::OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded)
{
	if (!UserId.IsValid() && bSucceeded && !HasUncommittedSaveData(UserId))
	{
		bWorldDirty = false;
	}
}