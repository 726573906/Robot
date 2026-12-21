#include "PetSubsystem.h"

#include "Engine/DataAsset.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "PetActor.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Modules/MechanicalCore/Data/MechanicalCoreSaveGame.h"
#include "Robot/Modules/Pet/Data/PetConfigDataAsset.h"
#include "SaveGame/PetSaveGame.h"
#include "TimerManager.h"

const FName UPetSubsystem::SaveParticipantName(TEXT("Pet"));

void UPetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
	if (UDataAssetSubsystem* DataAssets = GetGameInstance()->GetSubsystem<UDataAssetSubsystem>())
	{
		DataAssets->DataAssetLoaded.AddDynamic(this, &UPetSubsystem::OnDataAssetsLoaded);
	}
}

void UPetSubsystem::Deinitialize()
{
	if (UDataAssetSubsystem* DataAssets = GetGameInstance()->GetSubsystem<UDataAssetSubsystem>())
	{
		DataAssets->DataAssetLoaded.RemoveAll(this);
	}
	for (TPair<FString, TObjectPtr<APetActor>>& Pair : ActivePets)
	{
		if (IsValid(Pair.Value)) Pair.Value->Destroy();
	}
	ActivePets.Reset();
	SummonedPetKeys.Reset();
	if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(RefreshPetsTimer);
	Super::Deinitialize();
}

FString UPetSubsystem::GetSlotName() const
{
	return TEXT("Player.Pet");
}

TSubclassOf<UBaseSaveGame> UPetSubsystem::GetSaveGameClass()
{
	return UPetSaveGame::StaticClass();
}

UPetConfigDataAsset* UPetSubsystem::GetConfigDataAsset() const
{
	UDataAssetSubsystem* DataAssets = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	UPetConfigDataAsset* Config = nullptr;
	if (DataAssets)
	{
		DataAssets->GetConfigDataAsset<UPetConfigDataAsset>(UPetConfigDataAsset::GetPetConfigDataAssetName(), Config);
	}
	return Config;
}

bool UPetSubsystem::ResolvePetConfig(const FString& PetId, FPetConfig& OutConfig) const
{
	const UPetConfigDataAsset* Config = GetConfigDataAsset();
	return Config && Config->GetPetConfig(PetId, OutConfig);
}

bool UPetSubsystem::IsPetConfigured(const FString& PetId) const
{
	FPetConfig Config;
	return ResolvePetConfig(PetId, Config);
}

bool UPetSubsystem::ResolveEventConfig(const FName EventId, FPetEventConfig& OutConfig) const
{
	const UPetConfigDataAsset* Config = GetConfigDataAsset();
	return Config && Config->GetEventConfig(EventId, OutConfig);
}

void UPetSubsystem::RefreshPlayerPets(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid()) return;
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	if (!PlayerState || !PlayerState->CanPerformGameplayActions())
	{
		ClearPlayerSummons(UserId);
		DestroyPlayerPet(UserId);
		return;
	}
	UMechanicalCoreSubsystem* CoreSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
	TMap<int32, FString> DesiredPets;
	if (CoreSubsystem) CoreSubsystem->GetEquippedPetIds(UserId, DesiredPets);
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	TSet<FString> ValidCoreKeys;
	TMap<int32, FString> DesiredSummonedPets;
	for (const TPair<int32, FString>& Pair : DesiredPets)
	{
		const FString PetKey = MakePetKey(UserId, Pair.Key);
		FString CurrentPetId;
		bool bDamaged = false;
		if (!CoreSubsystem || !CoreSubsystem->GetEquippedPetCoreState(
			UserId, Pair.Key, CurrentPetId, bDamaged) || CurrentPetId != Pair.Value)
		{
			continue;
		}
		ValidCoreKeys.Add(PetKey);
		if (bDamaged)
		{
			SummonedPetKeys.Remove(PetKey);
		}
		else if (SummonedPetKeys.Contains(PetKey))
		{
			DesiredSummonedPets.Add(Pair.Key, Pair.Value);
		}
	}
	TArray<FString> StaleSummons;
	for (const FString& SummonedKey : SummonedPetKeys)
	{
		if (SummonedKey.StartsWith(UserKey + TEXT("|")) && !ValidCoreKeys.Contains(SummonedKey))
		{
			StaleSummons.Add(SummonedKey);
		}
	}
	for (const FString& StaleKey : StaleSummons) SummonedPetKeys.Remove(StaleKey);
	TArray<FString> KeysToRemove;
	for (const TPair<FString, TObjectPtr<APetActor>>& Pair : ActivePets)
	{
		if (!Pair.Key.StartsWith(UserKey + TEXT("|"))) continue;
		const FString SlotText = Pair.Key.RightChop(UserKey.Len() + 1);
		const int32 Slot = FCString::Atoi(*SlotText);
		const FString* DesiredPetId = DesiredSummonedPets.Find(Slot);
		if (!DesiredPetId || !IsValid(Pair.Value) || !Pair.Value->GetPetId().Equals(*DesiredPetId, ESearchCase::CaseSensitive))
		{
			KeysToRemove.Add(Pair.Key);
		}
	}
	for (const FString& Key : KeysToRemove)
	{
		if (TObjectPtr<APetActor>* Pet = ActivePets.Find(Key))
		{
			if (IsValid(*Pet)) (*Pet)->Destroy();
			ActivePets.Remove(Key);
		}
	}
	for (const TPair<int32, FString>& Pair : DesiredSummonedPets)
	{
		const FString PetKey = MakePetKey(UserId, Pair.Key);
		if (!ActivePets.Contains(PetKey)) SpawnPet(UserId, Pair.Key, Pair.Value);
	}
}

bool UPetSubsystem::CanSummonPet(const FUniqueNetIdRepl& UserId, const int32 CoreSlotIndex) const
{
	const ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	const UMechanicalCoreSubsystem* CoreSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
	FString PetId;
	bool bDamaged = false;
	const FString PetKey = MakePetKey(UserId, CoreSlotIndex);
	const TObjectPtr<APetActor>* Existing = ActivePets.Find(PetKey);
	return UserId.IsValid() && CoreSlotIndex >= 0 && PlayerState && PlayerState->HasAuthority()
		&& PlayerState->CanPerformGameplayActions() && CoreSubsystem
		&& CoreSubsystem->GetEquippedPetCoreState(UserId, CoreSlotIndex, PetId, bDamaged)
		&& !PetId.IsEmpty() && !bDamaged && !SummonedPetKeys.Contains(PetKey)
		&& (!Existing || !IsValid(*Existing));
}

bool UPetSubsystem::Server_SummonPet(const FUniqueNetIdRepl& UserId, const int32 CoreSlotIndex)
{
	if (!CanSummonPet(UserId, CoreSlotIndex))
	{
		return false;
	}
	const FString PetKey = MakePetKey(UserId, CoreSlotIndex);
	SummonedPetKeys.Add(PetKey);
	RefreshPlayerPets(UserId);
	const TObjectPtr<APetActor>* Spawned = ActivePets.Find(PetKey);
	if (!Spawned || !IsValid(*Spawned))
	{
		SummonedPetKeys.Remove(PetKey);
		return false;
	}
	return true;
}

void UPetSubsystem::HandlePlayerDeath(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid())
	{
		ClearPlayerSummons(UserId);
		DestroyPlayerPet(UserId);
	}
}

FString UPetSubsystem::MakePetKey(const FUniqueNetIdRepl& UserId, const int32 CoreSlotIndex) const
{
	return RobotPlayerIdentity::MakeKey(UserId) + TEXT("|") + LexToString(CoreSlotIndex);
}

bool UPetSubsystem::SpawnPet(const FUniqueNetIdRepl& UserId, const int32 CoreSlotIndex, const FString& PetId)
{
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	FPetConfig Config;
	UClass* PetClass = nullptr;
	if (!PlayerState || !ResolvePetConfig(PetId, Config)
		|| !Config.AppearanceActorClass.IsValid()
		|| !(PetClass = Config.AppearanceActorClass.TryLoadClass<APetActor>()))
	{
		return false;
	}
	APawn* Pawn = PlayerState->GetPawn();
	const FVector SpawnLocation = Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector;
	FActorSpawnParameters Params;
	Params.Owner = PlayerState;
	Params.Instigator = Pawn;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	APetActor* Pet = GetWorld()->SpawnActor<APetActor>(PetClass, SpawnLocation, FRotator::ZeroRotator, Params);
	if (!Pet)
	{
		return false;
	}
	Pet->InitializePet(PetId, CoreSlotIndex, Config, PlayerState);
	ActivePets.Add(MakePetKey(UserId, CoreSlotIndex), Pet);
	return true;
}

ARobotPlayerState* UPetSubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || !GetWorld() || !GetWorld()->GetGameState()) return nullptr;
	for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(Candidate);
		if (RobotState && RobotPlayerIdentity::Matches(RobotState->GetUniqueId(), UserId)) return RobotState;
	}
	return nullptr;
}

void UPetSubsystem::RefreshReadyPlayerPets()
{
	if (!GetWorld() || !GetWorld()->GetGameState()) return;
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(Candidate);
		if (PlayerState && PlayerState->GetUniqueId().IsValid()
			&& Server && Server->IsPlayerReady(PlayerState->GetUniqueId()))
		{
			RefreshPlayerPets(PlayerState->GetUniqueId());
		}
	}
}

void UPetSubsystem::DestroyPlayerPet(const FUniqueNetIdRepl& UserId)
{
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	TArray<FString> KeysToRemove;
	for (const TPair<FString, TObjectPtr<APetActor>>& Pair : ActivePets)
	{
		if (Pair.Key.StartsWith(UserKey + TEXT("|"))) KeysToRemove.Add(Pair.Key);
	}
	for (const FString& Key : KeysToRemove)
	{
		if (TObjectPtr<APetActor>* Existing = ActivePets.Find(Key))
		{
			if (IsValid(*Existing)) (*Existing)->Destroy();
			ActivePets.Remove(Key);
		}
	}
}

void UPetSubsystem::ClearPlayerSummons(const FUniqueNetIdRepl& UserId)
{
	const FString Prefix = RobotPlayerIdentity::MakeKey(UserId) + TEXT("|");
	TArray<FString> KeysToRemove;
	for (const FString& Key : SummonedPetKeys)
	{
		if (Key.StartsWith(Prefix)) KeysToRemove.Add(Key);
	}
	for (const FString& Key : KeysToRemove) SummonedPetKeys.Remove(Key);
}

APetActor* UPetSubsystem::GetPlayerPet(const FUniqueNetIdRepl& UserId) const
{
	TArray<APetActor*> Pets;
	GetPlayerPets(UserId, Pets);
	return Pets.IsEmpty() ? nullptr : Pets[0];
}

void UPetSubsystem::GetPlayerPets(const FUniqueNetIdRepl& UserId, TArray<APetActor*>& OutPets) const
{
	OutPets.Reset();
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	for (const TPair<FString, TObjectPtr<APetActor>>& Pair : ActivePets)
	{
		if (Pair.Key.StartsWith(UserKey + TEXT("|")) && IsValid(Pair.Value)) OutPets.Add(Pair.Value);
	}
	OutPets.Sort([](const APetActor& Left, const APetActor& Right)
	{
		return Left.GetCoreSlotIndex() < Right.GetCoreSlotIndex();
	});
}

bool UPetSubsystem::Server_TriggerPetEvent(APetActor* Pet, const FName EventId)
{
	if (!Pet || !Pet->HasAuthority() || EventId.IsNone()) return false;
	ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(Pet->GetOwner());
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	UPetSaveGame* SaveGame = GetSaveGame<UPetSaveGame>(UserId);
	FPetEventConfig Config;
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	if (!UserId.IsValid() || !SaveGame || !ResolveEventConfig(EventId, Config)
		|| !SaveGame->CanTriggerEvent(EventId, Now, Config.CooldownSeconds)) return false;
	const int64* PreviousTimestamp = SaveGame->LastEventTriggerUnixSeconds.Find(EventId);
	const bool bHadPreviousTimestamp = PreviousTimestamp != nullptr;
	const int64 OriginalTimestamp = PreviousTimestamp ? *PreviousTimestamp : 0;
	SaveGame->LastEventTriggerUnixSeconds.Add(EventId, Now);
	const TWeakObjectPtr<UPetSubsystem> WeakThis(this);
	const TWeakObjectPtr<APetActor> WeakPet(Pet);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, WeakPet, UserId, EventId, Config,
		bHadPreviousTimestamp, OriginalTimestamp](const bool bSaved)
	{
		UPetSubsystem* Subsystem = WeakThis.Get();
		if (!Subsystem || !bSaved)
		{
			if (Subsystem)
			{
				if (UPetSaveGame* Save = Subsystem->GetSaveGame<UPetSaveGame>(UserId))
				{
					if (bHadPreviousTimestamp) Save->LastEventTriggerUnixSeconds.Add(EventId, OriginalTimestamp);
					else Save->LastEventTriggerUnixSeconds.Remove(EventId);
				}
			}
			return;
		}
		if (APetActor* CurrentPet = WeakPet.Get())
		{
			CurrentPet->Server_SetEvent(EventId, Config.Text, Config.DisplayDurationSeconds);
		}
	});
	return true;
}

void UPetSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(SaveParticipantName);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UPetSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UPetSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerPlayerReady.AddDynamic(this, &UPetSubsystem::OnServerPlayerReady);
}

void UPetSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	ClearPlayerSummons(UserId);
	DestroyPlayerPet(UserId);
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded, UBaseSaveGame* InSaveGame)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			Server->CompletePlayerLoad(UserId, SaveParticipantName,
				bSucceeded && Cast<UPetSaveGame>(InSaveGame) != nullptr);
	});
}

void UPetSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (bLoadSucceeded)
	{
		// 登录和复活不自动召唤；只启动运行态巡检，等待玩家选择宠物核心并按技能键。
		RefreshPlayerPets(UserId);
		if (GetWorld() && !GetWorld()->GetTimerManager().IsTimerActive(RefreshPetsTimer))
		{
			GetWorld()->GetTimerManager().SetTimer(RefreshPetsTimer, this,
				&UPetSubsystem::RefreshReadyPlayerPets, 0.5f, true, 0.5f);
		}
	}
}

void UPetSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const TWeakObjectPtr<UPetSubsystem> WeakThis(this);
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->DeferUntilPlayerOffline(UserId, [WeakThis, UserId]()
		{
			if (UPetSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->ClearPlayerSummons(UserId);
				Subsystem->DestroyPlayerPet(UserId);
			}
		});
	}
	ServerSaveGame(UserId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, SaveParticipantName, bSucceeded);
		}
	});
}

void UPetSubsystem::OnDataAssetsLoaded()
{
	FString Error;
	if (UPetConfigDataAsset* Config = GetConfigDataAsset(); Config && !Config->ValidateConfiguration(Error))
	{
		UE_LOG(LogTemp, Error, TEXT("宠物配置校验失败：%s"), *Error);
	}
}
