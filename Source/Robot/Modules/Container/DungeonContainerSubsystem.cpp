#include "DungeonContainerSubsystem.h"

#include "DungeonContainerComponent.h"
#include "Data/ContainerConfigDataAsset.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Chest/TreasureChestSubsystem.h"
#include "Robot/Modules/Items/Data/ItemConfigDataAsset.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/WeatherTime/TimeSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"

namespace { const FName SaveParticipant(TEXT("DungeonContainer")); }

void UDungeonContainerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UDungeonContainerSubsystem::Deinitialize()
{
	if (UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr)
	{
		Server->OnServerStartGame.RemoveAll(this);
		Server->OnServerQuitGame.RemoveAll(this);
		Server->OnServerAutoSave.RemoveAll(this);
	}
	RegisteredContainers.Empty();
	PendingLoadPlayers.Empty();
	bWorldSaveReady = false;
	Super::Deinitialize();
}

void UDungeonContainerSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(SaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UDungeonContainerSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UDungeonContainerSubsystem::OnServerQuitGame);
	Server->OnServerAutoSave.AddDynamic(this, &UDungeonContainerSubsystem::OnServerAutoSave);
}

FString UDungeonContainerSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid()) return Super::GetSaveOwnerKey(UserId);
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (const UWorldContextSubsystem* Session = GameInstance->GetSubsystem<UWorldContextSubsystem>())
		{
			const FString Namespace = Session->GetWorldSaveNamespace();
			return Namespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *Namespace);
		}
	}
	return FString();
}

ERobotSaveScope UDungeonContainerSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString UDungeonContainerSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_DungeonContainer);
}

TSubclassOf<UBaseSaveGame> UDungeonContainerSubsystem::GetSaveGameClass()
{
	return UDungeonContainerSaveGame::StaticClass();
}

void UDungeonContainerSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	bWorldSaveReady = GetSaveGame<UDungeonContainerSaveGame>(UserId) != nullptr;
}

void UDungeonContainerSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid()) return;
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady || bWorldLoadInProgress) { if (bWorldSaveReady) CompletePendingLoads(true); return; }
	bWorldLoadInProgress = true;
	const FUniqueNetIdRepl WorldId;
	Server_LoadSaveGame(WorldId, [this, WorldId](const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* Loaded)
	{
		bWorldLoadInProgress = false;
		if (!bSucceeded || !Cast<UDungeonContainerSaveGame>(Loaded))
		{
			EnsureSaveGameAfterLoad(WorldId, bSucceeded, bSaveNotFound);
		}
		bWorldSaveReady = bSucceeded && Cast<UDungeonContainerSaveGame>(Loaded) != nullptr
			&& GetSaveGame<UDungeonContainerSaveGame>(WorldId) != nullptr;
		if (bWorldSaveReady)
		{
			Init(WorldId);
			InitializeRegisteredContainers();
		}
		CompletePendingLoads(bWorldSaveReady);
	});
}

void UDungeonContainerSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldId;
	if (!bWorldDirty)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			Server->CompletePlayerSave(UserId, SaveParticipant, true);
		return;
	}
	UDungeonContainerSaveGame* SaveGame = GetSaveGame<UDungeonContainerSaveGame>(WorldId);
	if (!SaveGame)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			Server->CompletePlayerSave(UserId, SaveParticipant, false);
		return;
	}
	Server_SaveSaveGame(WorldId, SaveGame, [this, UserId](bool bSucceeded)
	{
		bWorldDirty = !bSucceeded;
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			Server->CompletePlayerSave(UserId, SaveParticipant, bSucceeded);
	});
}

void UDungeonContainerSubsystem::CompletePendingLoads(bool bSucceeded)
{
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		const TMap<FString, FUniqueNetIdRepl> Pending = PendingLoadPlayers;
		PendingLoadPlayers.Empty();
		for (const TPair<FString, FUniqueNetIdRepl>& Pair : Pending)
			Server->CompletePlayerLoad(Pair.Value, SaveParticipant, bSucceeded);
	}
}

void UDungeonContainerSubsystem::OnServerAutoSave(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid() || !bWorldSaveReady || !bWorldDirty) return;
	// 事务保存可能已经提交了同一份数据；底层状态已 Clean 时只收敛本地提示，不重复写盘。
	if (!HasUncommittedSaveData(UserId)) bWorldDirty = false;
}

void UDungeonContainerSubsystem::MarkWorldDirty()
{
	bWorldDirty = true;
	MarkSaveDataChanged(FUniqueNetIdRepl());
}

void UDungeonContainerSubsystem::OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId,
	const bool bSucceeded)
{
	if (!UserId.IsValid() && bSucceeded && !HasUncommittedSaveData(UserId)) bWorldDirty = false;
}

void UDungeonContainerSubsystem::RegisterContainer(UDungeonContainerComponent* Container)
{
	if (!IsValid(Container) || !Container->HasAuthority() || Container->GetTreasureChestId().IsEmpty()) return;
	RegisteredContainers.Add(Container->GetTreasureChestId(), Container);
	if (bWorldSaveReady) InitializeContainer(Container);
}

void UDungeonContainerSubsystem::UnregisterContainer(UDungeonContainerComponent* Container)
{
	if (!Container) return;
	if (const TWeakObjectPtr<UDungeonContainerComponent>* Existing = RegisteredContainers.Find(Container->GetTreasureChestId());
		Existing && Existing->Get() == Container)
		RegisteredContainers.Remove(Container->GetTreasureChestId());
}

void UDungeonContainerSubsystem::InitializeRegisteredContainers()
{
	const TMap<FString, TWeakObjectPtr<UDungeonContainerComponent>> Containers = RegisteredContainers;
	for (const TPair<FString, TWeakObjectPtr<UDungeonContainerComponent>>& Pair : Containers)
	{
		if (UDungeonContainerComponent* Container = Pair.Value.Get()) InitializeContainer(Container);
		else RegisteredContainers.Remove(Pair.Key);
	}
}

void UDungeonContainerSubsystem::InitializeContainer(UDungeonContainerComponent* Container)
{
	if (!bWorldSaveReady || !IsValid(Container) || !Container->HasAuthority()) return;
	if (const UDungeonContainerSaveGame* Save =
		GetSaveGame<UDungeonContainerSaveGame>(FUniqueNetIdRepl());
		Save && Save->PendingContainerRefreshes.Contains(Container->GetTreasureChestId()))
	{
		ApplyPendingContainerRefresh(Container->GetTreasureChestId());
		return;
	}
	FTreasureChestData Data;
	UTreasureChestSubsystem* Chests = GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>();
	if (!Chests) return;
	if (!Chests->GetChestData(Container->GetTreasureChestId(), Data))
	{
		Data.UniqueId = Container->GetTreasureChestId();
		Data.bDepleted = true;
		Chests->SetChestData(Data);
		FDungeonContainerConfig Link;
		FDungeonRefreshState* State = nullptr;
		if (ResolveContainerConfig(Container->GetTreasureChestId(), Link)
			&& GetDungeonState(Link.DungeonId, State) && State)
		{
			State->PendingContainerIds.Add(Container->GetTreasureChestId());
			State->bRefreshPending = true;
			MarkWorldDirty();
		}
	}
	Container->Server_Init(Data);
}

bool UDungeonContainerSubsystem::GetCurrentDay(int64& OutDay) const
{
	const UTimeSubsystem* Time = GetGameInstance() ? GetGameInstance()->GetSubsystem<UTimeSubsystem>() : nullptr;
	if (!Time) return false;
	OutDay = FMath::Max<int64>(1, Time->GetCalendarSnapshot().DayNumber);
	return true;
}

bool UDungeonContainerSubsystem::GetDungeonState(const FString& DungeonId, FDungeonRefreshState*& OutState)
{
	OutState = nullptr;
	const FUniqueNetIdRepl WorldId;
	UDungeonContainerSaveGame* Save = GetSaveGame<UDungeonContainerSaveGame>(WorldId);
	if (!Save || DungeonId.IsEmpty()) return false;
	OutState = &Save->DungeonStates.FindOrAdd(DungeonId);
	return true;
}

bool UDungeonContainerSubsystem::MarkDungeonRefresh(const FString& DungeonId, const int64 Day)
{
	FDungeonRefreshState* State = nullptr;
	if (!GetDungeonState(DungeonId, State) || !State) return false;
	if (State->LastRefreshDay != Day)
	{
		UContainerConfigDataAsset* Config = GetContainerConfigDataAsset();
		FDungeonConfig Dungeon;
		if (!Config || !Config->GetDungeon(DungeonId, Dungeon)) return false;
		State->LastRefreshDay = Day;
		State->bRefreshPending = true;
		State->PendingContainerIds.Reset();
		for (const FString& ContainerId : Dungeon.ContainerIds)
		{
			State->PendingContainerIds.Add(ContainerId);
		}
		MarkWorldDirty();
	}
	return true;
}

bool UDungeonContainerSubsystem::ResolveContainerConfig(const FString& ContainerId, FDungeonContainerConfig& OutConfig) const
{
	UContainerConfigDataAsset* Config = const_cast<UDungeonContainerSubsystem*>(this)->GetContainerConfigDataAsset();
	return Config && Config->GetDungeonContainer(ContainerId, OutConfig);
}

bool UDungeonContainerSubsystem::ResolveTemplate(const FString& TemplateId, FContainerTemplateConfig& OutConfig) const
{
	UContainerConfigDataAsset* Config = const_cast<UDungeonContainerSubsystem*>(this)->GetContainerConfigDataAsset();
	return Config && Config->GetTemplate(TemplateId, OutConfig);
}

bool UDungeonContainerSubsystem::BuildRandomItems(const FContainerTemplateConfig& Template,
	TArray<FItemData>& OutItems) const
{
	UDataAssetSubsystem* Assets = GetGameInstance() ? GetGameInstance()->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	UItemConfigDataAsset* Items = nullptr;
	if (!Assets || !Assets->GetConfigDataAsset(UItemConfigDataAsset::GetItemConfigDataAssetName(), Items)
		|| !Items)
	{
		OutItems.Reset();
		return false;
	}
	Items->GetRandomItemsByType(Template.ItemType, Template.MinItems,
		Template.MaxItems, Template.LootRareValue, OutItems);
	return Template.MinItems <= 0 || !OutItems.IsEmpty();
}

bool UDungeonContainerSubsystem::Server_EnterDungeon(const FString& DungeonId, ARobotPlayerState* PlayerState)
{
	if (!bWorldSaveReady || DungeonId.IsEmpty() || !IsValid(PlayerState)
		|| !PlayerState->HasAuthority() || !PlayerState->CanPerformGameplayActions()) return false;
	int64 Day = 0;
	if (!GetCurrentDay(Day)) return false;
	FDungeonRefreshState* State = nullptr;
	if (!GetDungeonState(DungeonId, State) || !State) return false;
	if (State->LastRefreshDay == Day) return true;
	if (!MarkDungeonRefresh(DungeonId, Day)) return false;
	const FUniqueNetIdRepl WorldId;
	if (UDungeonContainerSaveGame* Save = GetSaveGame<UDungeonContainerSaveGame>(WorldId))
	{
		Server_SaveSaveGame(WorldId, Save, FRobotWriteSaveCallback());
	}
	return true;
}

bool UDungeonContainerSubsystem::Server_EnterRefreshTrigger(const FString& TriggerId,
	ARobotPlayerState* PlayerState)
{
	UContainerConfigDataAsset* Config = GetContainerConfigDataAsset();
	FDungeonRefreshTriggerConfig Trigger;
	return Config && Config->GetRefreshTrigger(TriggerId, Trigger)
		&& Server_EnterDungeon(Trigger.DungeonId, PlayerState);
}

bool UDungeonContainerSubsystem::Server_PrepareContainer(UDungeonContainerComponent* Container)
{
	if (!bWorldSaveReady || !IsValid(Container) || !Container->HasAuthority()) return false;
	FDungeonContainerConfig Link;
	if (!ResolveContainerConfig(Container->GetTreasureChestId(), Link)) return false;
	FContainerTemplateConfig Template;
	if (!ResolveTemplate(Link.TemplateId, Template)) return false;
	int64 Day = 0;
	if (!GetCurrentDay(Day)) return false;
	FDungeonRefreshState* State = nullptr;
	if (!GetDungeonState(Link.DungeonId, State) || !State) return false;
	if (State->LastRefreshDay <= 0)
	{
		State->LastRefreshDay = Day;
		MarkWorldDirty();
	}
	UTreasureChestSubsystem* Chests = GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>();
	if (!Chests) return false;
	if (Chests->IsRewardReadLocked(Container->GetTreasureChestId())) return false;
	UDungeonContainerSaveGame* DungeonSave = GetSaveGame<UDungeonContainerSaveGame>(FUniqueNetIdRepl());
	if (!DungeonSave) return false;
	if (DungeonSave->PendingContainerRefreshes.Contains(Container->GetTreasureChestId()))
	{
		// 刷新日志已落盘并转入异步应用，交互本身已成功受理。
		ApplyPendingContainerRefresh(Container->GetTreasureChestId());
		return true;
	}
	FTreasureChestData Existing;
	const bool bHasExisting = Chests->GetChestData(Container->GetTreasureChestId(), Existing);
	const bool bNeedsRefresh = !bHasExisting || State->PendingContainerIds.Contains(Container->GetTreasureChestId());
	if (bNeedsRefresh)
	{
		if (ActiveContainerRefreshes.Contains(Container->GetTreasureChestId())) return false;
		const bool bRoll = FMath::FRand() <= static_cast<float>(Link.RefreshProbability) / 10.0f;
		FDungeonContainerRefreshJournal Journal;
		Journal.DungeonId = Link.DungeonId;
		Journal.ContainerId = Container->GetTreasureChestId();
		Journal.Day = Day;
		Journal.bReplaceChestData = bRoll;
		if (bRoll)
		{
			Journal.ChestData.UniqueId = Container->GetTreasureChestId();
			Journal.ChestData.bOpened = false;
			if (!BuildRandomItems(Template, Journal.ChestData.ItemDatas))
			{
				return false;
			}
			Journal.ChestData.bDepleted = Journal.ChestData.ItemDatas.IsEmpty();
		}
		else
		{
			Journal.ChestData = Existing;
		}
		DungeonSave->PendingContainerRefreshes.Add(Journal.ContainerId, Journal);
		ActiveContainerRefreshes.Add(Journal.ContainerId);
		const FString ContainerId = Journal.ContainerId;
		const TWeakObjectPtr<UDungeonContainerSubsystem> WeakThis(this);
		Server_SaveSaveGame(FUniqueNetIdRepl(), DungeonSave,
			[WeakThis, ContainerId](const bool bPrepared)
			{
				if (UDungeonContainerSubsystem* Subsystem = WeakThis.Get())
				{
					Subsystem->ActiveContainerRefreshes.Remove(ContainerId);
					if (bPrepared) Subsystem->ApplyPendingContainerRefresh(ContainerId);
					else if (UDungeonContainerSaveGame* Save =
						Subsystem->GetSaveGame<UDungeonContainerSaveGame>(FUniqueNetIdRepl()))
					{
						Save->PendingContainerRefreshes.Remove(ContainerId);
					}
				}
			});
		// 已成功写入刷新日志并启动异步应用，首次交互应视为受理成功。
		return true;
	}
	else if (bHasExisting)
	{
		Container->Server_Init(Existing);
	}
	return true;
}

void UDungeonContainerSubsystem::ApplyPendingContainerRefresh(const FString& ContainerId)
{
	UDungeonContainerSaveGame* Save = GetSaveGame<UDungeonContainerSaveGame>(FUniqueNetIdRepl());
	const FDungeonContainerRefreshJournal* Journal = Save
		? Save->PendingContainerRefreshes.Find(ContainerId) : nullptr;
	if (!Journal || ActiveContainerRefreshes.Contains(ContainerId)) return;
	ActiveContainerRefreshes.Add(ContainerId);
	if (!Journal->bReplaceChestData)
	{
		CompletePendingContainerRefresh(ContainerId, true);
		return;
	}
	UTreasureChestSubsystem* Chests = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>() : nullptr;
	if (!Chests)
	{
		ActiveContainerRefreshes.Remove(ContainerId);
		return;
	}
	const TWeakObjectPtr<UDungeonContainerSubsystem> WeakThis(this);
	Chests->SetChestData(Journal->ChestData,
		[WeakThis, ContainerId](const bool bSaved)
		{
			if (UDungeonContainerSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->CompletePendingContainerRefresh(ContainerId, bSaved);
			}
		});
}

void UDungeonContainerSubsystem::CompletePendingContainerRefresh(const FString& ContainerId,
	const bool bChestSaved)
{
	UDungeonContainerSaveGame* Save = GetSaveGame<UDungeonContainerSaveGame>(FUniqueNetIdRepl());
	const FDungeonContainerRefreshJournal* Stored = Save
		? Save->PendingContainerRefreshes.Find(ContainerId) : nullptr;
	if (!Save || !Stored || !bChestSaved)
	{
		ActiveContainerRefreshes.Remove(ContainerId);
		return;
	}
	const FDungeonContainerRefreshJournal Journal = *Stored;
	FDungeonRefreshState* State = Save->DungeonStates.Find(Journal.DungeonId);
	if (!State)
	{
		ActiveContainerRefreshes.Remove(ContainerId);
		return;
	}
	State->ContainerRefreshDays.Add(ContainerId, Journal.Day);
	State->PendingContainerIds.Remove(ContainerId);
	State->bRefreshPending = !State->PendingContainerIds.IsEmpty();
	Save->PendingContainerRefreshes.Remove(ContainerId);
	if (UDungeonContainerComponent* Container = RegisteredContainers.FindRef(ContainerId).Get())
	{
		Container->Server_Init(Journal.ChestData);
	}
	MarkWorldDirty();
	const TWeakObjectPtr<UDungeonContainerSubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), Save,
		[WeakThis, ContainerId, Journal](const bool bSaved)
		{
			if (UDungeonContainerSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->ActiveContainerRefreshes.Remove(ContainerId);
				if (!bSaved)
				{
					if (UDungeonContainerSaveGame* Current =
						Subsystem->GetSaveGame<UDungeonContainerSaveGame>(FUniqueNetIdRepl()))
					{
						Current->PendingContainerRefreshes.Add(ContainerId, Journal);
					}
				}
			}
		});
}

UContainerConfigDataAsset* UDungeonContainerSubsystem::GetContainerConfigDataAsset()
{
	UDataAssetSubsystem* Assets = GetGameInstance() ? GetGameInstance()->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	UContainerConfigDataAsset* Result = nullptr;
	return Assets && Assets->GetConfigDataAsset(UContainerConfigDataAsset::GetContainerConfigDataAssetName(), Result)
		? Result : nullptr;
}
