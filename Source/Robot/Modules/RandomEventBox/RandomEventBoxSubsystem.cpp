#include "RandomEventBoxSubsystem.h"

#include "Engine/World.h"
#include "RandomEventBox.h"
#include "Data/RandomEventBoxConfigDataAsset.h"
#include "RandomEventDropActor.h"
#include "Components/BoxComponent.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Chest/TreasureChestSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/WeatherTime/TimeSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "TimerManager.h"

namespace
{
	const FName SaveParticipant(TEXT("RandomEventBox"));
	constexpr double RefreshCooldownGameDays = 2.0;
	constexpr double DropLifetimeGameDays = 1.0;
}

void URandomEventBoxSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(DropTickTimer, this,
			&URandomEventBoxSubsystem::TickDrops, 1.0f, true);
	}
}

void URandomEventBoxSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(DropTickTimer);
	RegisteredBoxes.Empty();
	ActiveDrops.Empty();
	PendingLoadPlayers.Empty();
	bWorldLoadInProgress = false;
	bWorldSaveReady = false;
	bWorldDirty = false;
	Super::Deinitialize();
}

void URandomEventBoxSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(SaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &URandomEventBoxSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &URandomEventBoxSubsystem::OnServerQuitGame);
}

FString URandomEventBoxSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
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

ERobotSaveScope URandomEventBoxSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

FString URandomEventBoxSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_RandomEventBox);
}

TSubclassOf<UBaseSaveGame> URandomEventBoxSubsystem::GetSaveGameClass()
{
	return URandomEventBoxSaveGame::StaticClass();
}

void URandomEventBoxSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	bWorldSaveReady = GetSaveGame<URandomEventBoxSaveGame>(UserId) != nullptr;
}

void URandomEventBoxSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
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
	Server_LoadSaveGame(WorldId, [this, WorldId](const bool bSucceeded, UBaseSaveGame* Loaded)
	{
		bWorldLoadInProgress = false;
		if (!bSucceeded || !Cast<URandomEventBoxSaveGame>(Loaded))
		{
			if (!GetSaveGame<URandomEventBoxSaveGame>(WorldId)) InitSaveGame(WorldId);
		}
		bWorldSaveReady = GetSaveGame<URandomEventBoxSaveGame>(WorldId) != nullptr;
		if (bWorldSaveReady) InitializeRegisteredBoxes();
		CompletePendingLoads(bWorldSaveReady);
	});
}

void URandomEventBoxSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	if (!bWorldDirty)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			Server->CompletePlayerSave(UserId, SaveParticipant, true);
		return;
	}
	const FUniqueNetIdRepl WorldId;
	if (URandomEventBoxSaveGame* Save = GetSaveGame<URandomEventBoxSaveGame>(WorldId))
	{
		Server_SaveSaveGame(WorldId, Save, [this, UserId](const bool bSucceeded)
		{
			bWorldDirty = !bSucceeded;
			if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
				Server->CompletePlayerSave(UserId, SaveParticipant, bSucceeded);
		});
	}
	else if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->CompletePlayerSave(UserId, SaveParticipant, false);
	}
}

void URandomEventBoxSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!Server) return;
	const TMap<FString, FUniqueNetIdRepl> Pending = PendingLoadPlayers;
	PendingLoadPlayers.Empty();
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Pending)
		Server->CompletePlayerLoad(Pair.Value, SaveParticipant, bSucceeded);
}

void URandomEventBoxSubsystem::RegisterEventBox(ARandomEventBox* EventBox)
{
	if (!IsValid(EventBox) || !EventBox->HasAuthority() || EventBox->BoxId.IsEmpty()) return;
	if (const TWeakObjectPtr<ARandomEventBox>* Existing = RegisteredBoxes.Find(EventBox->BoxId))
	{
		if (Existing->IsValid() && Existing->Get() != EventBox)
		{
			UE_LOG(LogTemp, Error, TEXT("随机事件盒子 BoxId 重复，拒绝后注册实例：%s"), *EventBox->BoxId);
			return;
		}
	}
	RegisteredBoxes.Add(EventBox->BoxId, EventBox);
	if (bWorldSaveReady) InitializeEventBox(EventBox);
}

void URandomEventBoxSubsystem::UnregisterEventBox(ARandomEventBox* EventBox)
{
	if (!EventBox) return;
	if (const TWeakObjectPtr<ARandomEventBox>* Existing = RegisteredBoxes.Find(EventBox->BoxId);
		Existing && Existing->Get() == EventBox)
	{
		RegisteredBoxes.Remove(EventBox->BoxId);
	}
}

URandomEventBoxConfigDataAsset* URandomEventBoxSubsystem::GetConfigDataAsset()
{
	UDataAssetSubsystem* Assets = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	URandomEventBoxConfigDataAsset* Config = nullptr;
	return Assets && Assets->GetConfigDataAsset(
		URandomEventBoxConfigDataAsset::GetRandomEventBoxConfigDataAssetName(), Config) ? Config : nullptr;
}

bool URandomEventBoxSubsystem::GetConfig(const ARandomEventBox* EventBox,
	FRandomEventBoxConfig& OutConfig) const
{
	if (!EventBox) return false;
	URandomEventBoxConfigDataAsset* Config = const_cast<URandomEventBoxSubsystem*>(this)->GetConfigDataAsset();
	return Config && Config->GetConfig(EventBox->GetConfigId(), OutConfig);
}

bool URandomEventBoxSubsystem::GetWorldGameTime(double& OutGameTime, double& OutDaySeconds) const
{
	const UTimeSubsystem* Time = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UTimeSubsystem>() : nullptr;
	if (Time)
	{
		const FWorldCalendarSnapshot Snapshot = Time->GetCalendarSnapshot();
		OutGameTime = FMath::Max(0.0, Time->GetTotalTime());
		OutDaySeconds = FMath::Max(1.0, static_cast<double>(Snapshot.RealMinutesPerGameDay) * 60.0);
		return FMath::IsFinite(OutGameTime) && FMath::IsFinite(OutDaySeconds);
	}
	OutGameTime = static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp());
	OutDaySeconds = 86400.0;
	return true;
}

bool URandomEventBoxSubsystem::BuildRewardData(const FRandomEventBoxConfig& Config,
	const FString& DropId, FTreasureChestData& OutData) const
{
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Inventory || DropId.IsEmpty()) return false;
	OutData = FTreasureChestData();
	OutData.UniqueId = DropId;
	for (const FRandomEventBoxReward& ConfigReward : Config.Rewards)
	{
		FItemConfig ItemConfig;
		FItemTypeConfig ItemTypeConfig;
		FRareConfig RareConfig;
		if (!ConfigReward.IsValid() || !Inventory->GetItemConfigsByItemId(
			ConfigReward.ItemId, ItemConfig, ItemTypeConfig, RareConfig)) return false;
		int64 Remaining = ConfigReward.Count;
		const int64 MaxStack = FMath::Max(1, Inventory->GetItemMaxStack(ConfigReward.ItemId));
		while (Remaining > 0)
		{
			if (OutData.ItemDatas.Num() >= 100) return false;
			FItemData& Item = OutData.ItemDatas.AddDefaulted_GetRef();
			Item.Slot = OutData.ItemDatas.Num() - 1;
			Item.ItemId = ConfigReward.ItemId;
			Item.Value = ConfigReward.Value;
			Item.Count = FMath::Min(Remaining, MaxStack);
			Remaining -= Item.Count;
		}
	}
	OutData.bOpened = false;
	OutData.bDepleted = OutData.ItemDatas.IsEmpty();
	return !OutData.ItemDatas.IsEmpty();
}

bool URandomEventBoxSubsystem::SpawnDrop(ARandomEventBox* EventBox,
	const FRandomEventBoxConfig& Config, FRandomEventBoxWorldState& State,
	const bool bRestoreAsLanded)
{
	if (!GetWorld() || !EventBox || ActiveDrops.Contains(EventBox->BoxId)) return false;
	const FString DropId = MakeDropId(EventBox->BoxId);
	FTreasureChestData RewardData;
	if (!BuildRewardData(Config, DropId, RewardData)) return false;
	const FTransform StartTransform = bRestoreAsLanded && State.DropTransform.IsValid()
		? State.DropTransform
		: FTransform(EventBox->GetActorRotation(),
			EventBox->GetActorLocation() + FVector(0.0f, 0.0f, Config.DropHeight));
	ARandomEventDropActor* Drop = GetWorld()->SpawnActorDeferred<ARandomEventDropActor>(
		ARandomEventDropActor::StaticClass(), StartTransform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
	if (!Drop) return false;
	Drop->Server_InitializeDrop(DropId, RewardData, Config, StartTransform, bRestoreAsLanded);
	Drop->FinishSpawning(StartTransform);
	ActiveDrops.Add(EventBox->BoxId, Drop);
	State.bDropActive = true;
	State.DropSpawnGameTime = State.DropSpawnGameTime >= 0.0 ? State.DropSpawnGameTime : 0.0;
	State.DropTransform = StartTransform;
	return true;
}

bool URandomEventBoxSubsystem::CleanupDrop(const FString& BoxId, FRandomEventBoxWorldState& State)
{
	const FString DropId = MakeDropId(BoxId);
	UTreasureChestSubsystem* Chests = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>() : nullptr;
	if (!Chests || !Chests->Server_RemoveChest(DropId)) return false;
	if (TWeakObjectPtr<ARandomEventDropActor>* Existing = ActiveDrops.Find(BoxId))
	{
		if (ARandomEventDropActor* Drop = Existing->Get()) Drop->Server_BeginExpireShrink();
		ActiveDrops.Remove(BoxId);
	}
	State.bDropActive = false;
	State.DropSpawnGameTime = -1.0;
	State.DropTransform = FTransform::Identity;
	bWorldDirty = true;
	return true;
}

void URandomEventBoxSubsystem::InitializeRegisteredBoxes()
{
	const TMap<FString, TWeakObjectPtr<ARandomEventBox>> Boxes = RegisteredBoxes;
	for (const TPair<FString, TWeakObjectPtr<ARandomEventBox>>& Pair : Boxes)
	{
		if (ARandomEventBox* Box = Pair.Value.Get()) InitializeEventBox(Box);
		else RegisteredBoxes.Remove(Pair.Key);
	}
}

void URandomEventBoxSubsystem::InitializeEventBox(ARandomEventBox* EventBox)
{
	if (!bWorldSaveReady || !EventBox) return;
	FRandomEventBoxConfig Config;
	if (!GetConfig(EventBox, Config))
	{
		UE_LOG(LogTemp, Error, TEXT("随机事件盒子找不到有效配置：BoxId=%s ConfigId=%s"),
			*EventBox->BoxId, *EventBox->GetConfigId());
		return;
	}
	if (EventBox->TriggerBox) EventBox->TriggerBox->SetBoxExtent(Config.TriggerExtent);
	URandomEventBoxSaveGame* Save = GetSaveGame<URandomEventBoxSaveGame>(FUniqueNetIdRepl());
	if (!Save) return;
	FRandomEventBoxWorldState& State = Save->Boxes.FindOrAdd(EventBox->BoxId);
	State.BoxId = EventBox->BoxId;
	double Now = 0.0;
	double DaySeconds = 86400.0;
	if (!GetWorldGameTime(Now, DaySeconds)) return;
	if (!State.bDropActive || State.DropSpawnGameTime < 0.0) return;
	if (Now - State.DropSpawnGameTime >= DropLifetimeGameDays * DaySeconds)
	{
		CleanupDrop(EventBox->BoxId, State);
		SaveWorldState();
		return;
	}
	if (!ActiveDrops.Contains(EventBox->BoxId))
	{
		if (SpawnDrop(EventBox, Config, State, true)) bWorldDirty = true;
	}
}

bool URandomEventBoxSubsystem::Server_PlayerEnteredEventBox(ARandomEventBox* EventBox,
	ARobotPlayerState* PlayerState)
{
	if (!bWorldSaveReady || !EventBox || !IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !PlayerState->CanPerformGameplayActions() || EventBox->BoxId.IsEmpty()) return false;
	FRandomEventBoxConfig Config;
	if (!GetConfig(EventBox, Config)) return false;
	if (EventBox->TriggerBox) EventBox->TriggerBox->SetBoxExtent(Config.TriggerExtent);
	URandomEventBoxSaveGame* Save = GetSaveGame<URandomEventBoxSaveGame>(FUniqueNetIdRepl());
	if (!Save) return false;
	FRandomEventBoxWorldState& State = Save->Boxes.FindOrAdd(EventBox->BoxId);
	State.BoxId = EventBox->BoxId;
	double Now = 0.0;
	double DaySeconds = 86400.0;
	if (!GetWorldGameTime(Now, DaySeconds)) return false;
	if (State.bDropActive && State.DropSpawnGameTime >= 0.0
		&& Now - State.DropSpawnGameTime >= DropLifetimeGameDays * DaySeconds)
	{
		if (!CleanupDrop(EventBox->BoxId, State)) return false;
	}
	if (State.LastTriggerGameTime >= 0.0
		&& Now - State.LastTriggerGameTime < RefreshCooldownGameDays * DaySeconds)
	{
		return false;
	}

	// 进入判定无论概率成功或失败都会进入世界共享的两天冷却。
	State.LastTriggerGameTime = Now;
	State.bDropActive = false;
	State.DropSpawnGameTime = -1.0;
	State.DropTransform = FTransform::Identity;
	if (FMath::FRand() < Config.TriggerProbability)
	{
		State.DropSpawnGameTime = Now;
		SpawnDrop(EventBox, Config, State, false);
	}
	bWorldDirty = true;
	SaveWorldState();
	return true;
}

void URandomEventBoxSubsystem::TickDrops()
{
	if (!bWorldSaveReady || !GetWorld() || GetWorld()->GetNetMode() == NM_Client) return;
	URandomEventBoxSaveGame* Save = GetSaveGame<URandomEventBoxSaveGame>(FUniqueNetIdRepl());
	if (!Save) return;
	double Now = 0.0;
	double DaySeconds = 86400.0;
	if (!GetWorldGameTime(Now, DaySeconds)) return;
	for (TPair<FString, FRandomEventBoxWorldState>& Pair : Save->Boxes)
	{
		FRandomEventBoxWorldState& State = Pair.Value;
		if (!State.bDropActive || State.DropSpawnGameTime < 0.0) continue;
		if (Now - State.DropSpawnGameTime >= DropLifetimeGameDays * DaySeconds)
		{
			CleanupDrop(Pair.Key, State);
		}
		else if (!ActiveDrops.Contains(Pair.Key))
		{
			if (const TWeakObjectPtr<ARandomEventBox>* BoxPtr = RegisteredBoxes.Find(Pair.Key))
			{
				if (ARandomEventBox* Box = BoxPtr->Get())
				{
					FRandomEventBoxConfig Config;
					if (GetConfig(Box, Config)) SpawnDrop(Box, Config, State, true);
				}
			}
		}
	}
	if (bWorldDirty) SaveWorldState();
}

void URandomEventBoxSubsystem::SaveWorldState()
{
	if (!bWorldSaveReady) return;
	const FUniqueNetIdRepl WorldId;
	URandomEventBoxSaveGame* Save = GetSaveGame<URandomEventBoxSaveGame>(WorldId);
	if (!Save) return;
	Server_SaveSaveGame(WorldId, Save,
		[this](const bool bSucceeded)
		{
			bWorldDirty = !bSucceeded;
		});
}

FString URandomEventBoxSubsystem::MakeDropId(const FString& BoxId)
{
	return BoxId.IsEmpty() ? FString() : FString::Printf(TEXT("RandomEventDrop_%s"), *BoxId);
}
