// Fill out your copyright notice in the Description page of Project Settings.


#include "PlayerDataSubsystem.h"
#include "Robot/Core/Map/MapManagerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Character/RobotCharacter.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/Components/RobotHealthComponent.h"
#include "Robot/Modules/Crafting/CraftingSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "GameFramework/GameStateBase.h"

namespace
{
	const FName PlayerDataSaveParticipant(TEXT("PlayerData"));
}

void UPlayerDataSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UPlayerDataSubsystem::Server_SaveRuntimeData(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UPlayerDynamicDataSaveGame* SaveGame = UserId.IsValid()
		? GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) : nullptr;
	FPlayerRuntimeSaveData RuntimeData;
	if (!SaveGame || !Server_CaptureRuntimeData(FindPlayerState(UserId), RuntimeData))
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->SetRuntimeData(RuntimeData);
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

void UPlayerDataSubsystem::Server_QueueRuntimeDataSave(const FUniqueNetIdRepl& UserId)
{
	UPlayerDynamicDataSaveGame* SaveGame = UserId.IsValid()
		? GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) : nullptr;
	FPlayerRuntimeSaveData RuntimeData;
	if (!SaveGame || !Server_CaptureRuntimeData(FindPlayerState(UserId), RuntimeData))
	{
		return;
	}
	SaveGame->SetRuntimeData(RuntimeData);
	ServerSaveGame(UserId);
}

void UPlayerDataSubsystem::Server_SaveRuntimeDataWithRecoveryReceipt(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FRobotWriteSaveCallback& Callback)
{
	UPlayerDynamicDataSaveGame* SaveGame = UserId.IsValid() && !TransactionId.IsEmpty()
		? GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) : nullptr;
	FPlayerRuntimeSaveData RuntimeData;
	if (!SaveGame || !Server_CaptureRuntimeData(FindPlayerState(UserId), RuntimeData))
	{
		if (Callback) Callback(false);
		return;
	}
	RuntimeData.AppliedRecoveryItemTransactionIds =
		SaveGame->GetRuntimeData().AppliedRecoveryItemTransactionIds;
	RuntimeData.AppliedRecoveryItemTransactionIds.AddUnique(TransactionId);
	while (RuntimeData.AppliedRecoveryItemTransactionIds.Num() > 256)
	{
		RuntimeData.AppliedRecoveryItemTransactionIds.RemoveAt(0);
	}
	SaveGame->SetRuntimeData(RuntimeData);
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

bool UPlayerDataSubsystem::HasAppliedRecoveryItemTransaction(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId) const
{
	const UPlayerDynamicDataSaveGame* SaveGame = UserId.IsValid() && !TransactionId.IsEmpty()
		? const_cast<UPlayerDataSubsystem*>(this)->GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) : nullptr;
	return SaveGame && SaveGame->GetRuntimeData().AppliedRecoveryItemTransactionIds.Contains(TransactionId);
}

void UPlayerDataSubsystem::RemoveRecoveryItemTransactionReceipt(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId)
{
	UPlayerDynamicDataSaveGame* SaveGame = UserId.IsValid()
		? GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) : nullptr;
	if (!SaveGame) return;
	FPlayerRuntimeSaveData RuntimeData = SaveGame->GetRuntimeData();
	RuntimeData.AppliedRecoveryItemTransactionIds.Remove(TransactionId);
	SaveGame->SetRuntimeData(RuntimeData);
}

bool UPlayerDataSubsystem::IsRuntimeDataLoaded(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() && const_cast<UPlayerDataSubsystem*>(this)
		->GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) != nullptr;
}

void UPlayerDataSubsystem::EnsureRuntimeDataLoaded(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	if (!UserId.IsValid())
	{
		if (Callback) Callback(false);
		return;
	}
	if (IsRuntimeDataLoaded(UserId))
	{
		if (Callback) Callback(true);
		return;
	}
	Server_LoadSaveGame(UserId,
		[Callback](const bool bSucceeded, const bool, UBaseSaveGame* SaveGame)
		{
			if (Callback) Callback(bSucceeded && Cast<UPlayerDynamicDataSaveGame>(SaveGame) != nullptr);
		});
}

void UPlayerDataSubsystem::Server_OnPlayerCharacterActivated(const FUniqueNetIdRepl& UserId)
{
	if (UserId.IsValid())
	{
		Init(UserId);
	}
}

void UPlayerDataSubsystem::Server_ApplyBuildingAttributeRepair(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId, const FGameplayTag Attribute, const float RestoreAmount,
	const FRobotWriteSaveCallback& Callback)
{
	FGuid ParsedTransaction;
	UPlayerDynamicDataSaveGame* SaveGame = UserId.IsValid()
		? GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) : nullptr;
	if (!SaveGame || !FGuid::Parse(TransactionId, ParsedTransaction) || !Attribute.IsValid()
		|| !FMath::IsFinite(RestoreAmount) || RestoreAmount <= 0.0f)
	{
		if (Callback) Callback(false);
		return;
	}
	if (SaveGame->GetRuntimeData().AppliedBuildingRepairTransactionIds.Contains(TransactionId))
	{
		if (Callback) Callback(true);
		return;
	}
	if (SaveGame->GetRuntimeData().AppliedBuildingRepairTransactionIds.Num() >= 64)
	{
		FPlayerRuntimeSaveData PrunedData = SaveGame->GetRuntimeData();
		const UCraftingSubsystem* Crafting = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
		if (Crafting)
		{
			PrunedData.AppliedBuildingRepairTransactionIds.RemoveAll(
				[Crafting](const FString& ExistingTransactionId)
				{
					return !Crafting->IsPlayerAttributeRepairTransactionPending(ExistingTransactionId);
				});
			SaveGame->SetRuntimeData(PrunedData);
		}
		if (SaveGame->GetRuntimeData().AppliedBuildingRepairTransactionIds.Num() >= 64)
		{
			if (Callback) Callback(false);
			return;
		}
	}
	ARobotPlayerState* PlayerState = nullptr;
	if (GetWorld() && GetWorld()->GetGameState())
	{
		for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
		{
			ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(Candidate);
			if (RobotState && RobotPlayerIdentity::Matches(RobotState->GetUniqueId(), UserId))
			{
				PlayerState = RobotState;
				break;
			}
		}
	}
	URobotAbilitySystemComponent* ASC = PlayerState ? PlayerState->GetRobotAbilitySystemComponent() : nullptr;
	if (!PlayerState || !PlayerState->HasAuthority() || !ASC || !ASC->CanPerformGameplayActions())
	{
		if (Callback) Callback(false);
		return;
	}
	const float Maximum = ASC->GetPlayerBaseAttributeLimit(Attribute);
	const float Original = FMath::Clamp(ASC->GetPlayerBaseAttributeValue(Attribute), 0.0f, Maximum);
	const float Repaired = FMath::Clamp(Original + RestoreAmount, 0.0f, Maximum);
	const float AppliedDelta = FMath::Max(0.0f, Repaired - Original);
	ASC->Server_SetPlayerBaseAttribute(Attribute, Repaired);
	FPlayerRuntimeSaveData RuntimeData;
	if (!Server_CaptureRuntimeData(FindPlayerState(UserId), RuntimeData))
	{
		ASC->Server_SetPlayerBaseAttribute(Attribute, Original);
		if (Callback) Callback(false);
		return;
	}
	RuntimeData.AppliedBuildingRepairTransactionIds =
		SaveGame->GetRuntimeData().AppliedBuildingRepairTransactionIds;
	RuntimeData.AppliedBuildingRepairTransactionIds.Add(TransactionId);
	SaveGame->SetRuntimeData(RuntimeData);
	const TWeakObjectPtr<UPlayerDataSubsystem> WeakThis(this);
	ServerSaveGame(UserId, [WeakThis, UserId, Attribute, AppliedDelta, TransactionId, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UPlayerDataSubsystem* Subsystem = WeakThis.Get())
			{
				ARobotPlayerState* CurrentPlayer = nullptr;
				if (Subsystem->GetWorld() && Subsystem->GetWorld()->GetGameState())
				{
					for (APlayerState* Candidate : Subsystem->GetWorld()->GetGameState()->PlayerArray)
					{
						ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(Candidate);
						if (RobotState && RobotPlayerIdentity::Matches(RobotState->GetUniqueId(), UserId))
						{
							CurrentPlayer = RobotState;
							break;
						}
					}
				}
				if (URobotAbilitySystemComponent* CurrentASC = CurrentPlayer
					? CurrentPlayer->GetRobotAbilitySystemComponent() : nullptr)
				{
					const float CurrentMaximum = CurrentASC->GetPlayerBaseAttributeLimit(Attribute);
					const float CurrentValue = CurrentASC->GetPlayerBaseAttributeValue(Attribute);
					CurrentASC->Server_SetPlayerBaseAttribute(Attribute,
						FMath::Clamp(CurrentValue - AppliedDelta, 0.0f, CurrentMaximum));
				}
				if (UPlayerDynamicDataSaveGame* CurrentSave =
					Subsystem->GetSaveGame<UPlayerDynamicDataSaveGame>(UserId))
				{
					FPlayerRuntimeSaveData Restored;
					if (!Subsystem->Server_CaptureRuntimeData(Subsystem->FindPlayerState(UserId), Restored))
					{
						Restored = CurrentSave->GetRuntimeData();
					}
					Restored.AppliedBuildingRepairTransactionIds.Remove(TransactionId);
					CurrentSave->SetRuntimeData(Restored);
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UPlayerDataSubsystem::Server_FinalizeBuildingAttributeRepair(const FUniqueNetIdRepl& UserId,
	const FString& TransactionId)
{
	UPlayerDynamicDataSaveGame* SaveGame = UserId.IsValid()
		? GetSaveGame<UPlayerDynamicDataSaveGame>(UserId) : nullptr;
	if (!SaveGame) return;
	FPlayerRuntimeSaveData RuntimeData = SaveGame->GetRuntimeData();
	if (RuntimeData.AppliedBuildingRepairTransactionIds.Remove(TransactionId) <= 0) return;
	SaveGame->SetRuntimeData(RuntimeData);
	ServerSaveGame(UserId);
}

FString UPlayerDataSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_DynamicData);
}

TSubclassOf<UBaseSaveGame> UPlayerDataSubsystem::GetSaveGameClass()
{
	return UPlayerDynamicDataSaveGame::StaticClass();
}

void UPlayerDataSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	if (RuntimeDataAppliedUsers.Contains(RobotPlayerIdentity::MakeKey(UserId)))
	{
		return;
	}
	if (const UPlayerDynamicDataSaveGame* SaveGame = GetSaveGame<UPlayerDynamicDataSaveGame>(UserId))
	{
		const FPlayerRuntimeSaveData& RuntimeData = SaveGame->GetRuntimeData();
		if (RuntimeData.bHasTransform || !RuntimeData.XAttribute.IsEmpty() || RuntimeData.bHasDeathState
			|| RuntimeData.bHasTemperature)
		{
			if (Server_ApplyRuntimeData(FindPlayerState(UserId), RuntimeData))
			{
				RuntimeDataAppliedUsers.Add(RobotPlayerIdentity::MakeKey(UserId));
			}
		}
	}
}

bool UPlayerDataSubsystem::Server_CaptureRuntimeData_Implementation(ARobotPlayerState* PlayerState,
	FPlayerRuntimeSaveData& OutData)
{
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	if (!PlayerState || !PlayerState->HasAuthority() || !UserId.IsValid()
		|| !GetWorld() || !GetWorld()->GetGameState())
	{
		return false;
	}
	if (const UPlayerDynamicDataSaveGame* ExistingSave = GetSaveGame<UPlayerDynamicDataSaveGame>(UserId))
	{
		// 建筑维修回执属于跨存档事务元数据，普通运行态采集不得把它覆盖掉。
		OutData.AppliedBuildingRepairTransactionIds =
			ExistingSave->GetRuntimeData().AppliedBuildingRepairTransactionIds;
		OutData.AppliedRecoveryItemTransactionIds =
			ExistingSave->GetRuntimeData().AppliedRecoveryItemTransactionIds;
	}
	if (APawn* Pawn = PlayerState->GetPawn())
	{
		OutData.bHasTransform = true;
		OutData.Transform = Pawn->GetActorTransform();
		if (const ARobotPlayerController* Controller = Cast<ARobotPlayerController>(PlayerState->GetPlayerController()))
		{
			const FName DungeonMapId = Controller->GetDungeonMapInUse();
			FTransform ReconnectTransform;
			if (!DungeonMapId.IsNone() && GetGameInstance())
			{
				if (const UMapManagerSubsystem* MapManager = GetGameInstance()->GetSubsystem<UMapManagerSubsystem>();
					MapManager && MapManager->GetDungeonReconnectPoint(DungeonMapId, ReconnectTransform))
				{
					OutData.Transform = ReconnectTransform;
				}
			}
		}
	}
	if (URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent())
	{
		if (const UPlayerBaseAttributeContainer* PlayerAttributes = ASC->GetPlayerBaseAttributeContainer())
		{
			OutData.XAttribute = PlayerAttributes->GetCurrentAttribute();
		}
		ASC->Server_GetAttributeRuntimeState(OutData.CurrentTemperature, OutData.ActiveBuffs,
			OutData.SavedDeathReason);
		OutData.bHasTemperature = true;
		OutData.SavedDeathState = ASC->DeathState;
		OutData.bHasDeathState = true;
		OutData.bHasNearDeathTimer = ASC->DeathState == ERobotDeathState::DBNO;
		OutData.NearDeathRemainingSeconds = OutData.bHasNearDeathTimer
			? ASC->GetNearDeathRemainingSeconds() : 0.0f;
		OutData.bManualReviveTransactionPending = ASC->IsManualRevivePending();
		OutData.ManualReviveTransactionId = OutData.bManualReviveTransactionPending
			? ASC->GetManualReviveTransactionId() : FString();
	}
	return OutData.bHasTransform || !OutData.XAttribute.IsEmpty() || OutData.bHasDeathState
		|| OutData.bHasTemperature;
}

bool UPlayerDataSubsystem::Server_ApplyRuntimeData_Implementation(ARobotPlayerState* PlayerState,
	const FPlayerRuntimeSaveData& Data)
{
	const FUniqueNetIdRepl UserId = PlayerState ? PlayerState->GetUniqueId() : FUniqueNetIdRepl();
	if (!PlayerState || !PlayerState->HasAuthority() || !UserId.IsValid()
		|| !GetWorld() || !GetWorld()->GetGameState())
	{
		return false;
	}
	bool bApplied = false;
	if (Data.bHasTransform)
	{
		if (APawn* Pawn = PlayerState->GetPawn())
		{
			FVector SafeLocation = Data.Transform.GetLocation();
			const FRotator SafeRotation = Data.Transform.Rotator();
			if (GetWorld()->FindTeleportSpot(Pawn, SafeLocation, SafeRotation))
			{
				Pawn->SetActorLocationAndRotation(SafeLocation, SafeRotation, false, nullptr,
					ETeleportType::TeleportPhysics);
			}
			else
			{
				// 保留 GameMode 已生成的安全出生位置；无效旧坐标不能阻止属性和死亡状态恢复。
				UE_LOG(LogTemp, Warning, TEXT("玩家存档位置没有可用落点，保留当前出生位置。UserId=%s"),
					*UserId.ToString());
			}
			bApplied = true;
		}
		else
		{
			return false;
		}
	}
	if (URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent())
	{
		if (!Data.XAttribute.IsEmpty() && !ASC->Server_InitializeAttributes(Data.XAttribute))
		{
			return false;
		}
		bApplied |= !Data.XAttribute.IsEmpty();
		if (Data.bHasDeathState)
		{
			ASC->DeathState = Data.SavedDeathState;
			if (APawn* Pawn = PlayerState->GetPawn())
			{
				if (ARobotCharacter* Character = Cast<ARobotCharacter>(Pawn))
				{
					if (URobotHealthComponent* Health = Character->GetRobotHealthComponent()) Health->HandleDeathStateChanged(ASC->DeathState);
					if (ASC->DeathState == ERobotDeathState::Death || ASC->DeathState == ERobotDeathState::DBNO)
						Character->DisableMovementAndCollision();
					else if (ASC->DeathState == ERobotDeathState::Alive) Character->EnableMovementAndCollision();
				}
			}
			bApplied = true;
		}
		if (Data.bHasTemperature && !ASC->Server_ApplyAttributeRuntimeState(
			Data.CurrentTemperature, Data.ActiveBuffs, Data.SavedDeathReason))
		{
			return false;
		}
		bApplied |= Data.bHasTemperature;
		if (Data.bHasDeathState && !ASC->Server_RestoreNearDeathCountdown(
			Data.bHasNearDeathTimer ? Data.NearDeathRemainingSeconds : 0.0f))
		{
			return false;
		}
		if (Data.bHasDeathState)
		{
			// 读档死亡角色仍需保留死亡位置，确保之后主动复活会正常掉落背包和核心。
			if (ASC->DeathState == ERobotDeathState::Death)
			{
				PlayerState->HandleServerDeath(false);
			}
			else if (ASC->DeathState == ERobotDeathState::Alive)
			{
				PlayerState->HandleServerRelife(false);
			}
			UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			const FString InventoryReviveTransactionId = InventorySubsystem
				? InventorySubsystem->GetPendingManualReviveTransactionId(UserId) : FString();
			const bool bHasPendingManualRevive = Data.bManualReviveTransactionPending
				|| !InventoryReviveTransactionId.IsEmpty();
			const FString ReviveTransactionId = !InventoryReviveTransactionId.IsEmpty()
				? InventoryReviveTransactionId : Data.ManualReviveTransactionId;
			if (bHasPendingManualRevive
				&& (ASC->DeathState == ERobotDeathState::Death || ASC->DeathState == ERobotDeathState::DBNO))
			{
				ASC->Server_RestorePendingManualRevive(ReviveTransactionId);
			}
			else if (!InventoryReviveTransactionId.IsEmpty() && ASC->DeathState == ERobotDeathState::Alive
				&& InventorySubsystem)
			{
				// 费用存档先于死亡状态存档落盘：按支付凭据保存的原背包快照自动退款。
				InventorySubsystem->RecoverManualReviveTransaction(UserId);
			}
		}
	}
	else if (!Data.XAttribute.IsEmpty()
		|| Data.bHasDeathState || Data.bHasTemperature)
	{
		return false;
	}
	return bApplied;
}

void UPlayerDataSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(PlayerDataSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UPlayerDataSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UPlayerDataSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerPlayerReady.AddDynamic(this, &UPlayerDataSubsystem::OnServerPlayerReady);
}

ARobotPlayerState* UPlayerDataSubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || !GetWorld() || !GetWorld()->GetGameState()) return nullptr;
	for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* RobotState = Cast<ARobotPlayerState>(Candidate);
		if (RobotState && RobotPlayerIdentity::Matches(RobotState->GetUniqueId(), UserId)) return RobotState;
	}
	return nullptr;
}

void UPlayerDataSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	RuntimeDataAppliedUsers.Remove(RobotPlayerIdentity::MakeKey(UserId));
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded,
		const bool bSaveNotFound, UBaseSaveGame* SaveGame)
	{
		if (!bSucceeded)
		{
			EnsureSaveGameAfterLoad(UserId, bSucceeded, bSaveNotFound);
		}
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerLoad(UserId, PlayerDataSaveParticipant,
				bSucceeded && Cast<UPlayerDynamicDataSaveGame>(SaveGame) != nullptr);
		}
	});
}

void UPlayerDataSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const TWeakObjectPtr<UPlayerDataSubsystem> WeakThis(this);
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->DeferUntilPlayerOffline(UserId, [WeakThis, UserId]()
		{
			if (UPlayerDataSubsystem* Subsystem = WeakThis.Get())
			{
				Subsystem->RuntimeDataAppliedUsers.Remove(RobotPlayerIdentity::MakeKey(UserId));
			}
		});
	}
	if (UPlayerDynamicDataSaveGame* SaveGame = GetSaveGame<UPlayerDynamicDataSaveGame>(UserId))
	{
		FPlayerRuntimeSaveData RuntimeData;
		if (Server_CaptureRuntimeData(FindPlayerState(UserId), RuntimeData))
		{
			SaveGame->SetRuntimeData(RuntimeData);
		}
		Server_SaveSaveGame(UserId, SaveGame, [this, UserId](const bool bSucceeded)
		{
			if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
			{
				ServerSubsystem->CompletePlayerSave(UserId, PlayerDataSaveParticipant, bSucceeded);
			}
		});
		return;
	}
	if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		ServerSubsystem->CompletePlayerSave(UserId, PlayerDataSaveParticipant, false);
	}
}

void UPlayerDataSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (bLoadSucceeded)
	{
		Init(UserId);
		if (UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>())
		{
			Inventory->RetryPendingRecoveryItemTransactions();
		}
	}
}
