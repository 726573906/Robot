// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotPlayerController.h"

#include "Robot/Core/GameMode/RobotGameMode.h"
#include "Robot/Core/Map/MapManagerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/RobotDeathState.h"
#include "Robot/Modules/Chest/TreasureChestComponent.h"
#include "Robot/Modules/Chest/TreasureChestSubsystem.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"
#include "Robot/Modules/Buildings/CoreRepair/CoreRepairBuilding.h"
#include "Robot/Modules/Mechanism/GameMechanismBase.h"
#include "Robot/Modules/Buildings/AttributeRepair/AttributeRepairBuilding.h"
#include "Robot/Modules/Buildings/Repair/RobotRepairTags.h"
#include "Robot/Modules/Buildings/Talent/TalentBuilding.h"
#include "Robot/Modules/Buildings/CoreCrafting/CoreCraftingBuilding.h"
#include "Robot/Modules/Buildings/CoreCrafting/CoreBlueprintSubsystem.h"
#include "Robot/Modules/Buildings/Codex/CodexBuilding.h"
#include "Robot/Modules/Buildings/Codex/CodexSubsystem.h"
#include "Robot/Modules/Buildings/Mining/MiningBuilding.h"
#include "Robot/Modules/Buildings/Mining/MiningSubsystem.h"
#include "Robot/Modules/Planting/PlantingBuilding.h"
#include "Robot/Modules/Planting/PlantingSubsystem.h"
#include "Robot/Modules/Dialogue/DialoguePresentationSubsystem.h"
#include "Robot/Modules/Dialogue/DialogueSubsystem.h"
#include "Robot/Modules/Dialogue/DialogueInteractionComponent.h"
#include "Robot/Modules/Items/BaseStorageComponent.h"
#include "Robot/Modules/GarbagePile/GarbagePileBuilding.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"
#include "Robot/Modules/Buildings/BuildingRecycler/BuildingRecyclerBuilding.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/Harvest/HarvestResourceComponent.h"
#include "Robot/Modules/ShopNPC/ShopNPCInteractionComponent.h"
#include "Robot/Modules/ShopNPC/BankNPCInteractionComponent.h"
#include "Robot/Modules/TalentTree/TalentTreeComponent.h"
#include "Robot/Modules/World/WorldMembershipComponent.h"
#include "Robot/Modules/Chat/WorldChatComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "TimerManager.h"

namespace
{
	const FName StreamingDamageImmunitySource(TEXT("LevelStreamingTeleport"));
	const FName MiniGameDamageImmunitySource(TEXT("MiniGameLock"));
	constexpr float TreasureChestRewardReadTickSeconds = 0.1f;

	const FItemData* FindClientItemAtSlot(const UInventoryComponent* Inventory, const int32 Slot)
	{
		if (!Inventory || Slot < 0)
		{
			return nullptr;
		}
		return Inventory->ItemDatas.ItemDatas.FindByPredicate([Slot](const FItemData& Item)
		{
			return Item.Slot == Slot;
		});
	}

	AActor* GetRewardReadContainerActor(const FTreasureChestRewardReadSession& Session)
	{
		if (Session.bGarbagePileRewardRead && Session.GarbagePileStorage.IsValid())
		{
			return Session.GarbagePileStorage->GetOwner();
		}
		if (!Session.bGarbagePileRewardRead && Session.TreasureChest.IsValid())
		{
			return Session.TreasureChest->GetOwner();
		}
		return nullptr;
	}

	bool IsLocalRequest(const ARobotPlayerController* Controller)
	{
		return IsValid(Controller) && Controller->IsLocalController();
	}

	FText GetDialogueFailureMessage(const EDialogueRequestResult Result)
	{
		switch (Result)
		{
		case EDialogueRequestResult::NotReady:
			return NSLOCTEXT("RobotPrompt", "DialogueNotReady", "对话数据或玩家存档尚未准备完成。");
		case EDialogueRequestResult::NotFound:
			return NSLOCTEXT("RobotPrompt", "DialogueNotFound", "没有找到指定的对话。");
		case EDialogueRequestResult::ConditionsNotMet:
			return NSLOCTEXT("RobotPrompt", "DialogueConditionsNotMet", "尚未满足该对话的触发条件。");
		case EDialogueRequestResult::InvalidState:
			return NSLOCTEXT("RobotPrompt", "DialogueInvalidState", "当前对话状态不允许执行此操作。");
		case EDialogueRequestResult::InvalidOption:
			return NSLOCTEXT("RobotPrompt", "DialogueInvalidOption", "该选项不存在或条件不满足。");
		case EDialogueRequestResult::InventoryRejected:
			return NSLOCTEXT("RobotPrompt", "DialogueInventoryRejected", "对话道具提交失败：物品不足或背包无法接收奖励。");
		case EDialogueRequestResult::SaveFailed:
			return NSLOCTEXT("RobotPrompt", "DialogueSaveFailed", "对话进度保存失败，可重试当前步骤且不会重复结算道具。");
		case EDialogueRequestResult::Busy:
			return NSLOCTEXT("RobotPrompt", "DialogueBusy", "上一项对话操作仍在处理中，请稍后重试。");
		case EDialogueRequestResult::ClientRejected:
		default:
			return NSLOCTEXT("RobotPrompt", "DialogueRequestRejected", "对话请求无效。");
		}
	}
}

ARobotPlayerController::ARobotPlayerController(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	WorldMembershipComponent = CreateDefaultSubobject<UWorldMembershipComponent>(TEXT("WorldMembershipComponent"));
	WorldChatComponent = CreateDefaultSubobject<UWorldChatComponent>(TEXT("WorldChatComponent"));
}

void ARobotPlayerController::Server_LockHero()
{
	Server_AcquireHeroLock(false);
}

void ARobotPlayerController::Server_UnlockHero()
{
	Server_ReleaseHeroLock(false);
}

bool ARobotPlayerController::Server_AcquireHeroLock(const bool bForMiniGame)
{
	if (!HasAuthority())
	{
		return false;
	}
	if (bForMiniGame)
	{
		if (MiniGameHeroLockCount > 0)
		{
			return true;
		}
		++MiniGameHeroLockCount;
	}
	else
	{
		if (bHeroLockedForStreaming)
		{
			return true;
		}
		bHeroLockedForStreaming = true;
	}
	const bool bWasLocked = ActiveHeroLockCount > 0;
	++ActiveHeroLockCount;
	// 每个持有者使用独立免疫来源，释放一方不会移除另一方的免疫。
	const FName ImmunitySource = bForMiniGame
		? MiniGameDamageImmunitySource : StreamingDamageImmunitySource;
	if (ARobotPlayerState* RobotPlayerState = GetRobotPlayerState())
	{
		if (URobotAbilitySystemComponent* AbilitySystem = RobotPlayerState->GetRobotAbilitySystemComponent())
		{
			AbilitySystem->Server_AddDamageImmunitySource(ImmunitySource);
		}
	}
	if (!bWasLocked)
	{
		SetIgnoreMoveInput(true);
		SetIgnoreLookInput(true);
		if (ACharacter* CharacterPawn = Cast<ACharacter>(GetPawn()))
		{
			StreamingLockedPawn = CharacterPawn;
			bStreamingPawnWasDamageable = CharacterPawn->CanBeDamaged();
			CharacterPawn->SetCanBeDamaged(false);
			if (UCharacterMovementComponent* Movement = CharacterPawn->GetCharacterMovement())
			{
				Movement->StopMovementImmediately();
				Movement->DisableMovement();
			}
		}
	}
	return true;
}

void ARobotPlayerController::Server_ReleaseHeroLock(const bool bForMiniGame)
{
	if (!HasAuthority())
	{
		return;
	}
	// 本方未持锁时不触碰共享状态，避免副本流送和小游戏互相解锁。
	if (bForMiniGame)
	{
		if (MiniGameHeroLockCount <= 0)
		{
			return;
		}
		--MiniGameHeroLockCount;
	}
	else
	{
		if (!bHeroLockedForStreaming)
		{
			return;
		}
		bHeroLockedForStreaming = false;
	}
	--ActiveHeroLockCount;
	const FName ImmunitySource = bForMiniGame
		? MiniGameDamageImmunitySource : StreamingDamageImmunitySource;
	if (ARobotPlayerState* RobotPlayerState = GetRobotPlayerState())
	{
		if (URobotAbilitySystemComponent* AbilitySystem = RobotPlayerState->GetRobotAbilitySystemComponent())
		{
			AbilitySystem->Server_RemoveDamageImmunitySource(ImmunitySource);
		}
	}
	if (ActiveHeroLockCount > 0)
	{
		return;
	}
	if (AActor* LockedPawn = StreamingLockedPawn.Get())
	{
		LockedPawn->SetCanBeDamaged(bStreamingPawnWasDamageable);
	}
	StreamingLockedPawn.Reset();
	const bool bKeepHeroLocked = !CanPerformGameplayActions();
	SetIgnoreMoveInput(bKeepHeroLocked);
	SetIgnoreLookInput(bKeepHeroLocked);
	if (ACharacter* CharacterPawn = Cast<ACharacter>(GetPawn()))
	{
		if (UCharacterMovementComponent* Movement = CharacterPawn->GetCharacterMovement())
		{
			if (bKeepHeroLocked)
			{
				Movement->StopMovementImmediately();
				Movement->DisableMovement();
			}
			else
			{
				Movement->SetMovementMode(MOVE_Walking);
			}
		}
	}
}

bool ARobotPlayerController::Server_LockHeroForMiniGame()
{
	return Server_AcquireHeroLock(true);
}

void ARobotPlayerController::Server_UnlockHeroForMiniGame()
{
	Server_ReleaseHeroLock(true);
}

void ARobotPlayerController::PostInitializeComponents()
{
	Super::PostInitializeComponents();
}

void ARobotPlayerController::BeginPlay()
{
	Super::BeginPlay();
}

void ARobotPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority())
	{
		CancelExistingRewardReads();
	}
	Super::EndPlay(EndPlayReason);
}

void ARobotPlayerController::NotifyClientPrompt(const FName Code, const FText& Message,
	const ERobotPromptSeverity Severity, const int32 RequestId)
{
	if (HasAuthority() && !IsLocalController())
	{
		Client_ReceivePrompt(Code, Message, Severity, RequestId);
		return;
	}

	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (URobotPromptSubsystem* PromptSubsystem = GameInstance->GetSubsystem<URobotPromptSubsystem>())
		{
			PromptSubsystem->ShowPrompt(Code, Message, Severity, RequestId);
		}
	}
}

void ARobotPlayerController::Req_ConfirmCreateNewSave_Implementation()
{
	if (!HasAuthority() || !PlayerState || !PlayerState->GetUniqueId().IsValid()) return;
	if (!USaveGameSubsystem::ConfirmCreateNewSaveForPlayer(GetGameInstance(), PlayerState->GetUniqueId()))
	{
		NotifyClientPrompt(TEXT("Save.RecoveryNotPending"),
			NSLOCTEXT("RobotSaveGame", "RecoveryNotPending", "当前没有等待确认的异常存档恢复请求。"),
			ERobotPromptSeverity::Warning);
	}
}

void ARobotPlayerController::Req_SubmitMechanismPassword(AActor* MechanismActor, const TArray<int32>& Digits)
{
	if (!IsLocalController()) return;
	Req_SubmitMechanismPasswordOnServer(MechanismActor, Digits);
}

void ARobotPlayerController::Req_SubmitMechanismPasswordOnServer_Implementation(AActor* MechanismActor,
	const TArray<int32>& Digits)
{
	AGameMechanismPassword* PasswordMechanism = Cast<AGameMechanismPassword>(MechanismActor);
	const bool bAccepted = CanPerformGameplayActions() && PasswordMechanism
		&& PasswordMechanism->Server_SubmitPassword(GetPawn(), Digits);
	if (!bAccepted)
	{
		NotifyClientPrompt(TEXT("Mechanism.PasswordRejected"),
			NSLOCTEXT("RobotMechanism", "PasswordRejected", "机关密码错误或当前无法操作。"),
			ERobotPromptSeverity::Warning);
		return;
	}
	NotifyClientPrompt(TEXT("Mechanism.PasswordAccepted"),
		NSLOCTEXT("RobotMechanism", "PasswordAccepted", "机关已开启。"),
		ERobotPromptSeverity::Info);
}
void ARobotPlayerController::Req_CancelSaveRecovery_Implementation()
{
	if (!HasAuthority() || !PlayerState || !PlayerState->GetUniqueId().IsValid()) return;
	if (!USaveGameSubsystem::CancelSaveRecoveryForPlayer(GetGameInstance(), PlayerState->GetUniqueId()))
	{
		NotifyClientPrompt(TEXT("Save.RecoveryNotPending"),
			NSLOCTEXT("RobotSaveGame", "RecoveryNotPending", "当前没有等待取消的异常存档恢复请求。"),
			ERobotPromptSeverity::Warning);
	}
}

void ARobotPlayerController::Client_ReceivePrompt_Implementation(const FName Code, const FText& Message,
	const ERobotPromptSeverity Severity, const int32 RequestId)
{
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (URobotPromptSubsystem* PromptSubsystem = GameInstance->GetSubsystem<URobotPromptSubsystem>())
		{
			PromptSubsystem->ShowPrompt(Code, Message, Severity, RequestId);
		}
	}
}

ARobotPlayerState* ARobotPlayerController::GetRobotPlayerState() const
{
	return Cast<ARobotPlayerState>(PlayerState);
}

bool ARobotPlayerController::CanPerformGameplayActions() const
{
	const ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	return RobotPlayerState && RobotPlayerState->CanPerformGameplayActions();
}

int32 ARobotPlayerController::AllocateContainerRequestId()
{
	if (NextContainerRequestId <= 0)
	{
		NextContainerRequestId = 1;
	}
	const int32 RequestId = NextContainerRequestId++;
	if (NextContainerRequestId <= 0)
	{
		NextContainerRequestId = 1;
	}
	return RequestId;
}

int32 ARobotPlayerController::AllocateDialogueRequestId()
{
	if (NextDialogueRequestId <= 0) NextDialogueRequestId = 1;
	const int32 RequestId = NextDialogueRequestId;
	NextDialogueRequestId = NextDialogueRequestId == MAX_int32 ? 1 : NextDialogueRequestId + 1;
	return RequestId;
}

void ARobotPlayerController::BroadcastDialogueClientRejected(const int32 RequestId,
	const FText& Message)
{
	OnDialogueRequestResult.Broadcast(RequestId, EDialogueRequestResult::ClientRejected,
		FDialogueNodeView());
	NotifyClientPrompt(TEXT("Dialogue.ClientValidationFailed"), Message,
		ERobotPromptSeverity::Warning, RequestId);
}

void ARobotPlayerController::BroadcastClientRejected(const int32 RequestId,
	const ERobotContainerOperation Operation, AActor* ContainerActor, const int32 Slot, const int64 Count)
{
	OnContainerRequestResult.Broadcast(RequestId, Operation, ERobotContainerRequestResult::ClientRejected,
		ContainerActor, Slot, Count);
	NotifyClientPrompt(TEXT("Container.ClientValidationFailed"),
		NSLOCTEXT("RobotPrompt", "ContainerClientValidationFailed",
			"容器操作无法提交：请确认角色状态、交互距离、槽位和物品数量。"),
		ERobotPromptSeverity::Warning, RequestId);
}

bool ARobotPlayerController::Req_OpenStorage(AActor* StorageActor)
{
	const int32 RequestId = AllocateContainerRequestId();
	UBaseStorageComponent* Storage = IsValid(StorageActor)
		? StorageActor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Storage) || !Storage->Client_IsInitialized()
		|| !Storage->Client_IsWithinAccessRange(GetPawn()))
	{
		BroadcastClientRejected(RequestId, ERobotContainerOperation::Open, StorageActor, INDEX_NONE, 0);
		return false;
	}
	Req_OpenStorageOnServer(StorageActor, RequestId);
	return true;
}

bool ARobotPlayerController::Req_TakeStorageItem(AActor* StorageActor,
	const int32 StorageSlot, const int64 Count)
{
	const int32 RequestId = AllocateContainerRequestId();
	UBaseStorageComponent* Storage = IsValid(StorageActor)
		? StorageActor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UInventoryComponent* Inventory = RobotPlayerState ? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* SourceItem = FindClientItemAtSlot(Storage, StorageSlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Storage) || !Storage->Client_IsInitialized()
		|| !Storage->Client_IsWithinAccessRange(GetPawn()) || StorageSlot < 0 || Count <= 0
		|| !SourceItem || SourceItem->Count < Count || !Inventory
		|| !Inventory->Client_CanReceiveItemData(*SourceItem, Count))
	{
		BroadcastClientRejected(RequestId, ERobotContainerOperation::Take, StorageActor, StorageSlot, Count);
		return false;
	}
	Req_TakeStorageItemOnServer(StorageActor, StorageSlot, Count, RequestId);
	return true;
}

bool ARobotPlayerController::Req_PutStorageItem(AActor* StorageActor,
	const int32 InventorySlot, const int32 StorageSlot, const int64 Count)
{
	const int32 RequestId = AllocateContainerRequestId();
	UBaseStorageComponent* Storage = IsValid(StorageActor)
		? StorageActor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UInventoryComponent* Inventory = RobotPlayerState ? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* SourceItem = FindClientItemAtSlot(Inventory, InventorySlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Storage) || !Storage->Client_IsInitialized()
		|| !Storage->Client_IsWithinAccessRange(GetPawn()) || InventorySlot < 0 || StorageSlot < 0 || Count <= 0
		|| !SourceItem || SourceItem->Count < Count
		|| !Storage->Client_CanReceiveItemData(*SourceItem, Count, StorageSlot))
	{
		BroadcastClientRejected(RequestId, ERobotContainerOperation::Put, StorageActor, StorageSlot, Count);
		return false;
	}
	Req_PutStorageItemOnServer(StorageActor, InventorySlot, StorageSlot, Count, RequestId);
	return true;
}

bool ARobotPlayerController::Req_OpenTreasureChest(AActor* TreasureChestActor)
{
	const int32 RequestId = AllocateContainerRequestId();
	UTreasureChestComponent* TreasureChest = IsValid(TreasureChestActor)
		? TreasureChestActor->GetComponentByClass<UTreasureChestComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(TreasureChest) || !TreasureChest->Client_IsInitialized()
		|| !TreasureChest->Client_IsWithinAccessRange(GetPawn()))
	{
		BroadcastClientRejected(RequestId, ERobotContainerOperation::Open, TreasureChestActor, INDEX_NONE, 0);
		return false;
	}
	Req_OpenTreasureChestOnServer(TreasureChestActor, RequestId);
	return true;
}

bool ARobotPlayerController::Req_TakeTreasureChestItem(AActor* TreasureChestActor,
	const int32 ChestSlot, const int64 Count)
{
	const int32 RequestId = AllocateContainerRequestId();
	UTreasureChestComponent* TreasureChest = IsValid(TreasureChestActor)
		? TreasureChestActor->GetComponentByClass<UTreasureChestComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UInventoryComponent* Inventory = RobotPlayerState ? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* SourceItem = FindClientItemAtSlot(TreasureChest, ChestSlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(TreasureChest) || !TreasureChest->Client_IsInitialized()
		|| !TreasureChest->Client_IsWithinAccessRange(GetPawn()) || ChestSlot < 0 || Count <= 0
		|| !SourceItem || SourceItem->Count < Count || !Inventory
		|| !Inventory->Client_CanReceiveItemData(*SourceItem, Count))
	{
		BroadcastClientRejected(RequestId, ERobotContainerOperation::Take, TreasureChestActor, ChestSlot, Count);
		return false;
	}
	Req_TakeTreasureChestItemOnServer(TreasureChestActor, ChestSlot, Count, RequestId);
	return true;
}

bool ARobotPlayerController::Req_PutTreasureChestItem(AActor* TreasureChestActor,
	const int32 InventorySlot, const int32 ChestSlot, const int64 Count)
{
	const int32 RequestId = AllocateContainerRequestId();
	UTreasureChestComponent* TreasureChest = IsValid(TreasureChestActor)
		? TreasureChestActor->GetComponentByClass<UTreasureChestComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UInventoryComponent* Inventory = RobotPlayerState ? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* SourceItem = FindClientItemAtSlot(Inventory, InventorySlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(TreasureChest) || !TreasureChest->Client_IsInitialized()
		|| !TreasureChest->Client_IsWithinAccessRange(GetPawn()) || InventorySlot < 0 || ChestSlot < 0 || Count <= 0
		|| !SourceItem || SourceItem->Count < Count
		|| !TreasureChest->Client_CanReceiveItemData(*SourceItem, Count, ChestSlot))
	{
		BroadcastClientRejected(RequestId, ERobotContainerOperation::Put, TreasureChestActor, ChestSlot, Count);
		return false;
	}
	Req_PutTreasureChestItemOnServer(TreasureChestActor, InventorySlot, ChestSlot, Count, RequestId);
	return true;
}

bool ARobotPlayerController::Req_CancelTreasureChestRewardRead()
{
	const int32 RequestId = AllocateContainerRequestId();
	if (!IsLocalRequest(this))
	{
		BroadcastClientRejected(RequestId, ERobotContainerOperation::CancelRead, nullptr, INDEX_NONE, 0);
		return false;
	}
	Req_CancelTreasureChestRewardReadOnServer(RequestId);
	return true;
}

bool ARobotPlayerController::Req_StartCrafting(AActor* BuildingActor, const FString& RecipeId)
{
	const int32 RequestId = AllocateContainerRequestId();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Crafting) || RecipeId.IsEmpty()
		|| !Crafting->Client_IsWithinAccessRange(GetPawn()) || !Crafting->Client_CanStartCrafting(RecipeId))
	{
		OnCraftingRequestResult.Broadcast(RequestId, ERobotCraftingOperation::Start,
			ERobotContainerRequestResult::ClientRejected, BuildingActor, RecipeId, INDEX_NONE, 0);
		NotifyClientPrompt(TEXT("Crafting.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CraftingStartValidationFailed", "无法开始制作：配方、材料、距离或当前状态不满足要求。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_StartCraftingOnServer(BuildingActor, RecipeId, RequestId);
	return true;
}

bool ARobotPlayerController::Req_CancelCrafting(AActor* BuildingActor)
{
	const int32 RequestId = AllocateContainerRequestId();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Crafting) || !Crafting->Client_IsWithinAccessRange(GetPawn())
		|| !Crafting->IsCrafting())
	{
		OnCraftingRequestResult.Broadcast(RequestId, ERobotCraftingOperation::Cancel,
			ERobotContainerRequestResult::ClientRejected, BuildingActor, FString(), INDEX_NONE, 0);
		NotifyClientPrompt(TEXT("Crafting.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CraftingCancelValidationFailed", "无法取消制作：当前没有可取消的制作或已离开交互范围。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_CancelCraftingOnServer(BuildingActor, RequestId);
	return true;
}

bool ARobotPlayerController::Req_TakeCraftingItem(AActor* BuildingActor,
	const int32 CraftingSlot, const int64 Count)
{
	const int32 RequestId = AllocateContainerRequestId();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UInventoryComponent* Inventory = RobotPlayerState
		? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* SourceItem = FindClientItemAtSlot(Crafting, CraftingSlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Crafting) || !Crafting->Client_IsWithinAccessRange(GetPawn())
		|| Crafting->IsRepairing() || CraftingSlot < 0 || Count <= 0
		|| !SourceItem || SourceItem->Count < Count || !Inventory
		|| !Inventory->Client_CanReceiveItemData(*SourceItem, Count))
	{
		OnCraftingRequestResult.Broadcast(RequestId, ERobotCraftingOperation::Take,
			ERobotContainerRequestResult::ClientRejected, BuildingActor, FString(), CraftingSlot, Count);
		NotifyClientPrompt(TEXT("Crafting.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CraftingTakeValidationFailed", "无法取出物品：请检查槽位、数量、背包容量和设施状态。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_TakeCraftingItemOnServer(BuildingActor, CraftingSlot, Count, RequestId);
	return true;
}

bool ARobotPlayerController::Req_PutCraftingItem(AActor* BuildingActor, const int32 InventorySlot,
	const int32 CraftingSlot, const int64 Count)
{
	const int32 RequestId = AllocateContainerRequestId();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UInventoryComponent* Inventory = RobotPlayerState
		? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* SourceItem = FindClientItemAtSlot(Inventory, InventorySlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Crafting) || !Crafting->Client_IsWithinAccessRange(GetPawn())
		|| InventorySlot < 0 || CraftingSlot < 0 || Count <= 0 || !SourceItem || SourceItem->Count < Count
		|| Crafting->IsRepairing() || !Crafting->Client_IsInputItemAllowed(*SourceItem)
		|| !Crafting->Client_CanReceiveItemData(*SourceItem, Count, CraftingSlot))
	{
		OnCraftingRequestResult.Broadcast(RequestId, ERobotCraftingOperation::Put,
			ERobotContainerRequestResult::ClientRejected, BuildingActor, FString(), CraftingSlot, Count);
		NotifyClientPrompt(TEXT("Crafting.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CraftingPutValidationFailed", "无法放入物品：请检查物品类型、槽位、数量和设施状态。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_PutCraftingItemOnServer(BuildingActor, InventorySlot, CraftingSlot, Count, RequestId);
	return true;
}

bool ARobotPlayerController::Req_StartBuildingRecycling(AActor* BuildingActor)
{
	const int32 RequestId = AllocateContainerRequestId();
	UBuildingRecyclerComponent* Recycler = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UBuildingRecyclerComponent>() : nullptr;
	UBaseStorageComponent* Storage = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Recycler || !Storage
		|| !Storage->Client_IsWithinAccessRange(GetPawn()) || !Recycler->Client_CanStartRecycling())
	{
		OnBuildingRecycleResult.Broadcast(RequestId, false, BuildingActor);
		NotifyClientPrompt(TEXT("BuildingRecycler.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "BuildingRecyclerStartFailed",
				"无法开始回收：请先取走产物，并确认已放入不超过 10 个建筑道具。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_StartBuildingRecyclingOnServer(BuildingActor, RequestId);
	return true;
}

bool ARobotPlayerController::Req_StartBuildingRepair(AActor* BuildingActor,
	const TArray<FBuildingRepairItemRequest>& Requests)
{
	const int32 RequestId = AllocateContainerRequestId();
	UGameInstance* GameInstance = GetGameInstance();
	UBuildingManagerSubsystem* BuildingManager = GameInstance
		? GameInstance->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	ABaseBuilding* Building = Cast<ABaseBuilding>(BuildingActor);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !BuildingManager
		|| !Building || !Building->IsWithinRepairAccessRange(GetPawn())
		|| !BuildingManager->Client_CanStartBuildingRepair(Building, Requests))
	{
		NotifyClientPrompt(TEXT("BuildingRepair.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "BuildingRepairValidationFailed",
				"无法开始维修：请确认建筑耐久、维修道具和当前维修状态。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_StartBuildingRepairOnServer(BuildingActor, Requests, RequestId);
	return true;
}
bool ARobotPlayerController::Req_StartCoreRepair(AActor* BuildingActor, const int32 CoreSlot)
{
	const int32 RequestId = AllocateContainerRequestId();
	UCoreRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreRepairComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Repair)
		|| !Repair->Client_IsWithinAccessRange(GetPawn()) || !Repair->Client_CanStartCoreRepair(CoreSlot))
	{
		OnCraftingRequestResult.Broadcast(RequestId, ERobotCraftingOperation::Start,
			ERobotContainerRequestResult::ClientRejected, BuildingActor,
			RobotRepairTags::RepairType_CoreItem.GetTag().ToString(), CoreSlot, 1);
		NotifyClientPrompt(TEXT("Repair.CoreValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CoreRepairValidationFailed", "无法开始核心维修：请检查核心、材料、距离和维修台状态。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_StartCoreRepairOnServer(BuildingActor, CoreSlot, RequestId);
	return true;
}

bool ARobotPlayerController::Req_EquipMechanicalCore(AActor* BuildingActor,
	const FString& CoreItemId, const int32 PreferredSlot)
{
	const int32 RequestId = AllocateContainerRequestId();
	UCoreRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreRepairComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Repair)
		|| !Repair->Client_IsWithinAccessRange(GetPawn()) || !Repair->Client_CanOperateCore()
		|| CoreItemId.IsEmpty())
	{
		NotifyClientPrompt(TEXT("MechanicalCore.StationRequired"),
			NSLOCTEXT("RobotPrompt", "MechanicalCoreStationRequired",
				"核心安装必须在核心维修台旁进行。"), ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_EquipMechanicalCoreOnServer(BuildingActor, CoreItemId, PreferredSlot, RequestId);
	return true;
}

bool ARobotPlayerController::Req_UnequipMechanicalCore(AActor* BuildingActor, const int32 CoreSlot)
{
	const int32 RequestId = AllocateContainerRequestId();
	UCoreRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreRepairComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Repair)
		|| !Repair->Client_IsWithinAccessRange(GetPawn()) || !Repair->Client_CanOperateCore()
		|| CoreSlot < 0)
	{
		NotifyClientPrompt(TEXT("MechanicalCore.StationRequired"),
			NSLOCTEXT("RobotPrompt", "MechanicalCoreStationRequired",
				"核心卸载必须在核心维修台旁进行。"), ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_UnequipMechanicalCoreOnServer(BuildingActor, CoreSlot, RequestId);
	return true;
}

bool ARobotPlayerController::Req_StartPlayerAttributeRepair(AActor* BuildingActor,
	const FGameplayTag Attribute, const int64 MaterialCount)
{
	const int32 RequestId = AllocateContainerRequestId();
	UPlayerAttributeRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UPlayerAttributeRepairComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !IsValid(Repair)
		|| !Repair->Client_IsWithinAccessRange(GetPawn())
		|| !Repair->Client_CanStartPlayerAttributeRepair(RobotPlayerState, Attribute, MaterialCount))
	{
		OnCraftingRequestResult.Broadcast(RequestId, ERobotCraftingOperation::Start,
			ERobotContainerRequestResult::ClientRejected, BuildingActor,
			Attribute.ToString(), INDEX_NONE, MaterialCount);
		NotifyClientPrompt(TEXT("Repair.AttributeValidationFailed"),
			NSLOCTEXT("RobotPrompt", "AttributeRepairValidationFailed", "无法开始属性维修：属性、材料、距离或当前状态不满足要求。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_StartPlayerAttributeRepairOnServer(BuildingActor, Attribute, MaterialCount, RequestId);
	return true;
}

bool ARobotPlayerController::Req_UpgradeTalent(AActor* BuildingActor, const FGameplayTag Node)
{
	UTalentBuildingComponent* TalentBuilding = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UTalentBuildingComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	URobotTalentTreeComponent* TalentTree = RobotPlayerState
		? RobotPlayerState->GetTalentTreeComponent() : nullptr;
	int32 RequestId = INDEX_NONE;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !TalentBuilding || !TalentTree
		|| !TalentBuilding->Client_IsWithinAccessRange(GetPawn())
		|| !TalentTree->Client_PrepareBuildingUpgrade(Node, RequestId))
	{
		NotifyClientPrompt(TEXT("Talent.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "TalentValidationFailed", "无法升级天赋：节点、资源、前置条件、距离或角色状态不满足要求。"),
			ERobotPromptSeverity::Warning, RequestId);
		return false;
	}
	Req_UpgradeTalentOnServer(BuildingActor, Node, RequestId);
	return true;
}

bool ARobotPlayerController::Req_LearnCoreBlueprint(AActor* BuildingActor, const int32 InventorySlot)
{
	UCoreCraftingComponent* Workbench = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreCraftingComponent>() : nullptr;
	const ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	const UInventoryComponent* Inventory = RobotPlayerState
		? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* Source = FindClientItemAtSlot(Inventory, InventorySlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Workbench || !Source
		|| !Workbench->Client_IsWithinAccessRange(GetPawn())
		|| !Workbench->IsBlueprintItemConfigured(Source->ItemId))
	{
		OnCoreBlueprintResult.Broadcast(false, Source ? Source->ItemId : FString(), TArray<FString>());
		NotifyClientPrompt(TEXT("CoreBlueprint.ClientValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CoreBlueprintLearnValidationFailed", "无法学习图纸：请确认图纸物品、背包槽位和工作台距离。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_LearnCoreBlueprintOnServer(BuildingActor, InventorySlot);
	return true;
}

bool ARobotPlayerController::Req_QueryCoreBlueprints(AActor* BuildingActor)
{
	const UCoreCraftingComponent* Workbench = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreCraftingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Workbench
		|| !Workbench->Client_IsWithinAccessRange(GetPawn()))
	{
		OnCoreBlueprintResult.Broadcast(false, FString(), TArray<FString>());
		NotifyClientPrompt(TEXT("CoreBlueprint.QueryRejected"),
			NSLOCTEXT("RobotPrompt", "CoreBlueprintQueryRejected", "无法查询核心图纸：当前角色或工作台状态无效。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_QueryCoreBlueprintsOnServer(BuildingActor);
	return true;
}

bool ARobotPlayerController::Req_SubmitCodexItem(AActor* BuildingActor, const int32 InventorySlot)
{
	const UCodexBuildingComponent* Codex = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	const ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	const UInventoryComponent* Inventory = RobotPlayerState
		? RobotPlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const FItemData* Source = FindClientItemAtSlot(Inventory, InventorySlot);
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Codex || !Source
		|| !Codex->Client_IsWithinAccessRange(GetPawn()) || !Codex->IsItemAllowed(Source->ItemId))
	{
		OnCodexOperationResult.Broadcast(false, Source ? Source->ItemId : FString(), false);
		NotifyClientPrompt(TEXT("Codex.SubmitValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CodexSubmitValidationFailed", "无法提交图鉴物品：物品、槽位、距离或图鉴规则不满足要求。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_SubmitCodexItemOnServer(BuildingActor, InventorySlot);
	return true;
}

bool ARobotPlayerController::Req_RemoveCodexItem(AActor* BuildingActor, const FString& ItemId,
	const int32 InventorySlot)
{
	const UCodexBuildingComponent* Codex = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Codex || ItemId.IsEmpty()
		|| InventorySlot < 0 || !Codex->Client_IsWithinAccessRange(GetPawn()))
	{
		OnCodexOperationResult.Broadcast(false, ItemId, true);
		NotifyClientPrompt(TEXT("Codex.RemoveValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CodexRemoveValidationFailed", "无法取回图鉴物品：条目、目标槽位或交互距离无效。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_RemoveCodexItemOnServer(BuildingActor, ItemId, InventorySlot);
	return true;
}

bool ARobotPlayerController::Req_QueryCodexPlayers(AActor* BuildingActor, const int32 PlayerOffset, const int32 PlayerLimit)
{
	const UCodexBuildingComponent* Codex = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Codex
		|| !Codex->Client_IsWithinAccessRange(GetPawn()) || PlayerOffset < 0 || PlayerLimit <= 0 || PlayerLimit > 64)
	{
		OnCodexPlayerPageResult.Broadcast(false, FCodexPlayerPage());
		NotifyClientPrompt(TEXT("Codex.QueryValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CodexPlayerQueryValidationFailed", "无法查询图鉴列表：分页参数、距离或角色状态无效。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_QueryCodexPlayersOnServer(BuildingActor, PlayerOffset, PlayerLimit);
	return true;
}

bool ARobotPlayerController::Req_QueryCodexEntries(AActor* BuildingActor, const FString& TargetUserKey, const int32 EntryOffset, const int32 EntryLimit)
{
	const UCodexBuildingComponent* Codex = IsValid(BuildingActor) ? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Codex || !Codex->Client_IsWithinAccessRange(GetPawn()) || TargetUserKey.IsEmpty() || TargetUserKey.Len() > 256 || EntryOffset < 0 || EntryLimit <= 0 || EntryLimit > 128)
	{
		OnCodexEntryPageResult.Broadcast(FCodexEntryPage());
		NotifyClientPrompt(TEXT("Codex.QueryValidationFailed"),
			NSLOCTEXT("RobotPrompt", "CodexEntryQueryValidationFailed", "无法查询该玩家的图鉴：目标或分页参数无效。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_QueryCodexEntriesOnServer(BuildingActor, TargetUserKey, EntryOffset, EntryLimit);
	return true;
}

bool ARobotPlayerController::Req_SelectMiningMineral(AActor* BuildingActor, const FName MineralType)
{
	const UMiningBuildingComponent* Mining = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UMiningBuildingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Mining || MineralType.IsNone()
		|| !Mining->FindRule(MineralType) || !Mining->Client_IsWithinAccessRange(GetPawn()))
	{
		OnMiningOperationResult.Broadcast(false, MineralType, 0);
		NotifyClientPrompt(TEXT("Mining.SelectValidationFailed"),
			NSLOCTEXT("RobotPrompt", "MiningSelectValidationFailed", "无法选择矿物：矿物类型、距离或矿机状态无效。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_SelectMiningMineralOnServer(BuildingActor, MineralType);
	return true;
}

bool ARobotPlayerController::Req_ClaimMiningOutput(AActor* BuildingActor, const int32 InventorySlot)
{
	const UMiningBuildingComponent* Mining = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UMiningBuildingComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Mining || InventorySlot < 0
		|| !Mining->Client_IsWithinAccessRange(GetPawn()))
	{
		OnMiningOperationResult.Broadcast(false, Mining ? Mining->GetMineralType() : NAME_None, 0);
		NotifyClientPrompt(TEXT("Mining.ClaimValidationFailed"),
			NSLOCTEXT("RobotPrompt", "MiningClaimValidationFailed", "无法领取矿物：目标槽位、距离或矿机状态无效。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_ClaimMiningOutputOnServer(BuildingActor, InventorySlot);
	return true;
}

bool ARobotPlayerController::Req_PlantSeed(AActor* BuildingActor, const int32 InventorySlot)
{
	UPlantingBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<UPlantingBuildingComponent>():nullptr;
	if(!CanPerformGameplayActions()||!IsLocalRequest(this)||!C||InventorySlot<0||!C->Client_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return false;}Req_PlantSeedOnServer(BuildingActor,InventorySlot);return true;
}
bool ARobotPlayerController::Req_UsePlantAccelerator(AActor* BuildingActor,const int32 InventorySlot)
{
	UPlantingBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<UPlantingBuildingComponent>():nullptr;
	if(!CanPerformGameplayActions()||!IsLocalRequest(this)||!C||InventorySlot<0||!C->Client_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return false;}Req_UsePlantAcceleratorOnServer(BuildingActor,InventorySlot);return true;
}
bool ARobotPlayerController::Req_HarvestPlant(AActor* BuildingActor,const int32 InventorySlot)
{
	UPlantingBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<UPlantingBuildingComponent>():nullptr;
	if(!CanPerformGameplayActions()||!IsLocalRequest(this)||!C||InventorySlot<0||!C->Client_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return false;}Req_HarvestPlantOnServer(BuildingActor,InventorySlot);return true;
}
bool ARobotPlayerController::Req_PutHybridSeed(AActor* BuildingActor,const int32 InventorySlot,const int32 HybridSlot)
{
	USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr;
	if(!CanPerformGameplayActions()||!IsLocalRequest(this)||!C||InventorySlot<0||(HybridSlot!=0&&HybridSlot!=1)||!C->Client_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return false;}Req_PutHybridSeedOnServer(BuildingActor,InventorySlot,HybridSlot);return true;
}
bool ARobotPlayerController::Req_TakeHybridSeed(AActor* BuildingActor,const int32 HybridSlot,const int32 InventorySlot)
{
	USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr;
	if(!CanPerformGameplayActions()||!IsLocalRequest(this)||!C||InventorySlot<0||(HybridSlot!=0&&HybridSlot!=1)||!C->Client_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return false;}Req_TakeHybridSeedOnServer(BuildingActor,HybridSlot,InventorySlot);return true;
}
bool ARobotPlayerController::Req_StartSeedHybrid(AActor* BuildingActor)
{
	USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr;
	if(!CanPerformGameplayActions()||!IsLocalRequest(this)||!C||!C->Client_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return false;}Req_StartSeedHybridOnServer(BuildingActor);return true;
}
bool ARobotPlayerController::Req_CollectSeedHybrid(AActor* BuildingActor,const int32 InventorySlot)
{
	USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr;
	if(!CanPerformGameplayActions()||!IsLocalRequest(this)||!C||InventorySlot<0||!C->Client_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return false;}Req_CollectSeedHybridOnServer(BuildingActor,InventorySlot);return true;
}

bool ARobotPlayerController::Req_OpenShop(AActor* ShopNPCActor)
{
	UShopNPCInteractionComponent* ShopInteraction = IsValid(ShopNPCActor)
		? ShopNPCActor->GetComponentByClass<UShopNPCInteractionComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !ShopInteraction
		|| !ShopInteraction->Client_CanOpen(GetPawn()))
	{
		NotifyClientPrompt(TEXT("Shop.OpenValidationFailed"),
			NSLOCTEXT("RobotPrompt", "ShopOpenValidationFailed", "无法打开商店：请靠近商人并确认当前角色状态。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_OpenShopOnServer(ShopNPCActor);
	return true;
}

bool ARobotPlayerController::Req_OpenBank(AActor* BankNPCActor)
{
	UBankNPCInteractionComponent* BankInteraction = IsValid(BankNPCActor)
		? BankNPCActor->GetComponentByClass<UBankNPCInteractionComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !BankInteraction
		|| !BankInteraction->Client_CanOpen(GetPawn()))
	{
		NotifyClientPrompt(TEXT("Bank.OpenValidationFailed"),
			NSLOCTEXT("RobotPrompt", "BankOpenValidationFailed", "无法打开银行：请靠近银行并确认当前角色状态。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_OpenBankOnServer(BankNPCActor);
	return true;
}

bool ARobotPlayerController::Req_InteractHarvestResource(AActor* ResourceActor)
{
	UHarvestResourceComponent* Resource = IsValid(ResourceActor)
		? ResourceActor->GetComponentByClass<UHarvestResourceComponent>() : nullptr;
	if (!CanPerformGameplayActions() || !IsLocalRequest(this) || !Resource
		|| !Resource->Client_CanInteract(GetPawn()))
	{
		NotifyClientPrompt(TEXT("Harvest.InteractValidationFailed"),
			NSLOCTEXT("RobotPrompt", "HarvestValidationFailed", "无法采集：资源不可用、距离不足或角色状态无效。"),
			ERobotPromptSeverity::Warning);
		return false;
	}
	Req_InteractHarvestResourceOnServer(ResourceActor);
	return true;
}

bool ARobotPlayerController::Req_StartDialogue(AActor* DialogueActor)
{
	const int32 RequestId = AllocateDialogueRequestId();
	const UDialogueInteractionComponent* Interaction = IsValid(DialogueActor)
		? DialogueActor->GetComponentByClass<UDialogueInteractionComponent>() : nullptr;
	if (!IsLocalRequest(this) || !CanPerformGameplayActions() || !Interaction
		|| !ActiveDialogueId.IsNone() || !Interaction->Client_CanStart(GetPawn()))
	{
		BroadcastDialogueClientRejected(RequestId,
			NSLOCTEXT("RobotPrompt", "DialogueStartValidationFailed",
				"无法开始对话：交互目标、距离或当前角色状态无效。"));
		return false;
	}
	Req_StartDialogueOnServer(DialogueActor, RequestId);
	return true;
}

bool ARobotPlayerController::Req_AdvanceDialogue()
{
	const int32 RequestId = AllocateDialogueRequestId();
	if (!IsLocalRequest(this) || !CanPerformGameplayActions() || ActiveDialogueId.IsNone())
	{
		BroadcastDialogueClientRejected(RequestId,
			NSLOCTEXT("RobotPrompt", "DialogueAdvanceValidationFailed", "当前没有可继续的对话。"));
		return false;
	}
	Req_AdvanceDialogueOnServer(RequestId);
	return true;
}

bool ARobotPlayerController::Req_SelectDialogueOption(const FName OptionId)
{
	const int32 RequestId = AllocateDialogueRequestId();
	if (!IsLocalRequest(this) || !CanPerformGameplayActions()
		|| ActiveDialogueId.IsNone() || OptionId.IsNone())
	{
		BroadcastDialogueClientRejected(RequestId,
			NSLOCTEXT("RobotPrompt", "DialogueOptionValidationFailed", "无法选择该对话选项。"));
		return false;
	}
	Req_SelectDialogueOptionOnServer(OptionId, RequestId);
	return true;
}

bool ARobotPlayerController::Req_EndDialogue()
{
	const int32 RequestId = AllocateDialogueRequestId();
	if (!IsLocalRequest(this) || ActiveDialogueId.IsNone())
	{
		BroadcastDialogueClientRejected(RequestId,
			NSLOCTEXT("RobotPrompt", "DialogueEndValidationFailed", "当前没有可关闭的对话。"));
		return false;
	}
	Req_EndDialogueOnServer(RequestId);
	return true;
}

void ARobotPlayerController::Req_OpenStorageOnServer_Implementation(AActor* StorageActor,
	const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UBaseStorageComponent* Storage = IsValid(StorageActor)
		? StorageActor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
	const bool bGarbagePile = IsValid(StorageActor) && StorageActor->IsA<AGarbagePileBuilding>();
	if (bGarbagePile)
	{
		if (!CanPerformGameplayActions() || !IsValid(RobotPlayerState) || !IsValid(Storage)
			|| HasActiveRewardRead())
		{
			Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Open,
				ERobotContainerRequestResult::ServerRejected, StorageActor, INDEX_NONE, 0);
			return;
		}
		TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
		TWeakObjectPtr<UBaseStorageComponent> WeakStorage(Storage);
		TWeakObjectPtr<ARobotPlayerState> WeakPicker(RobotPlayerState);
		TWeakObjectPtr<AActor> WeakStorageActor(StorageActor);
		TSharedRef<bool> bCallbackInvoked = MakeShared<bool>(false);
		bRewardReadOpenPending = true;
		const bool bStarted = Storage->Server_OpenForRewardRead(RobotPlayerState,
			[WeakThis, WeakStorage, WeakPicker, WeakStorageActor, RequestId, bCallbackInvoked](const bool bOpened)
			{
				*bCallbackInvoked = true;
				if (ARobotPlayerController* Controller = WeakThis.Get())
				{
					Controller->bRewardReadOpenPending = false;
					const bool bReadStarted = bOpened && WeakStorage.IsValid() && WeakPicker.IsValid()
						&& Controller->StartGarbagePileRewardRead(WeakStorage.Get(), WeakPicker.Get(), RequestId);
					Controller->Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Open,
						bReadStarted ? ERobotContainerRequestResult::Accepted
						: ERobotContainerRequestResult::ServerRejected,
						WeakStorageActor.Get(), INDEX_NONE, 0);
				}
			});
		if (!bStarted && !*bCallbackInvoked)
		{
			bRewardReadOpenPending = false;
			Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Open,
				ERobotContainerRequestResult::ServerRejected, StorageActor, INDEX_NONE, 0);
		}
		return;
	}
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Storage)
		&& Storage->Server_Open(RobotPlayerState);
	Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Open,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		StorageActor, INDEX_NONE, 0);
}

void ARobotPlayerController::Req_TakeStorageItemOnServer_Implementation(AActor* StorageActor,
	const int32 StorageSlot, const int64 Count, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UBaseStorageComponent* Storage = IsValid(StorageActor)
		? StorageActor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Storage)
		&& Storage->Server_TakeItem(RobotPlayerState, StorageSlot, Count);
	Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Take,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		StorageActor, StorageSlot, Count);
}

void ARobotPlayerController::Req_PutStorageItemOnServer_Implementation(AActor* StorageActor,
	const int32 InventorySlot, const int32 StorageSlot, const int64 Count, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UBaseStorageComponent* Storage = IsValid(StorageActor)
		? StorageActor->GetComponentByClass<UBaseStorageComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Storage)
		&& Storage->Server_PutItem(RobotPlayerState, InventorySlot, StorageSlot, Count);
	Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Put,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		StorageActor, StorageSlot, Count);
}

void ARobotPlayerController::Req_OpenTreasureChestOnServer_Implementation(AActor* TreasureChestActor,
	const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UTreasureChestComponent* TreasureChest = IsValid(TreasureChestActor)
		? TreasureChestActor->GetComponentByClass<UTreasureChestComponent>() : nullptr;
	if (!CanPerformGameplayActions() || HasActiveRewardRead()
		|| !IsValid(RobotPlayerState) || !IsValid(TreasureChest))
	{
		Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Open,
			ERobotContainerRequestResult::ServerRejected, TreasureChestActor, INDEX_NONE, 0);
		return;
	}
	TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	TWeakObjectPtr<UTreasureChestComponent> WeakChest(TreasureChest);
	TWeakObjectPtr<ARobotPlayerState> WeakPicker(RobotPlayerState);
	TWeakObjectPtr<AActor> WeakChestActor(TreasureChestActor);
	TSharedRef<bool> bCallbackInvoked = MakeShared<bool>(false);
	bRewardReadOpenPending = true;
	const bool bStarted = TreasureChest->Server_OpenForRewardRead(RobotPlayerState,
		[WeakThis, WeakChest, WeakPicker, WeakChestActor, RequestId, bCallbackInvoked](const bool bOpened)
		{
			*bCallbackInvoked = true;
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->bRewardReadOpenPending = false;
				const bool bReadStarted = bOpened && WeakChest.IsValid() && WeakPicker.IsValid()
					&& Controller->StartTreasureChestRewardRead(WeakChest.Get(), WeakPicker.Get(), RequestId);
				Controller->Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Open,
					bReadStarted ? ERobotContainerRequestResult::Accepted
					: ERobotContainerRequestResult::ServerRejected,
					WeakChestActor.Get(), INDEX_NONE, 0);
			}
		});
	if (!bStarted && !*bCallbackInvoked)
	{
		bRewardReadOpenPending = false;
		Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Open,
			ERobotContainerRequestResult::ServerRejected, TreasureChestActor, INDEX_NONE, 0);
	}
}

void ARobotPlayerController::Req_TakeTreasureChestItemOnServer_Implementation(AActor* TreasureChestActor,
	const int32 ChestSlot, const int64 Count, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UTreasureChestComponent* TreasureChest = IsValid(TreasureChestActor)
		? TreasureChestActor->GetComponentByClass<UTreasureChestComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(TreasureChest)
		&& TreasureChest->Server_TakeItem(RobotPlayerState, ChestSlot, Count);
	Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Take,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		TreasureChestActor, ChestSlot, Count);
}

void ARobotPlayerController::Req_PutTreasureChestItemOnServer_Implementation(AActor* TreasureChestActor,
	const int32 InventorySlot, const int32 ChestSlot, const int64 Count, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UTreasureChestComponent* TreasureChest = IsValid(TreasureChestActor)
		? TreasureChestActor->GetComponentByClass<UTreasureChestComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(TreasureChest)
		&& TreasureChest->Server_PutItem(RobotPlayerState, InventorySlot, ChestSlot, Count);
	Client_ContainerRequestResult(RequestId, ERobotContainerOperation::Put,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		TreasureChestActor, ChestSlot, Count);
}

void ARobotPlayerController::Req_CancelTreasureChestRewardReadOnServer_Implementation(const int32 RequestId)
{
	int32 SessionId = INDEX_NONE;
	AActor* ChestActor = nullptr;
	int32 Slot = INDEX_NONE;
	int64 Count = 0;
	for (const TPair<int32, FTreasureChestRewardReadSession>& Pair : ActiveTreasureChestRewardReads)
	{
		const FTreasureChestRewardReadSession& Session = Pair.Value;
		if (Session.OwnerController.Get() != this)
		{
			continue;
		}
		SessionId = Pair.Key;
		ChestActor = GetRewardReadContainerActor(Session);
		if (Session.Entries.IsValidIndex(Session.CurrentIndex))
		{
			Slot = Session.Entries[Session.CurrentIndex].Slot;
			Count = Session.Entries[Session.CurrentIndex].Count;
		}
		break;
	}
	const bool bCancelled = SessionId != INDEX_NONE;
	if (bCancelled)
	{
		StopTreasureChestRewardRead(SessionId, ERobotTreasureChestRewardReadState::Cancelled, true, true);
	}
	Client_ContainerRequestResult(RequestId, ERobotContainerOperation::CancelRead,
		bCancelled ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		ChestActor, Slot, Count);
}

bool ARobotPlayerController::StartTreasureChestRewardRead(UTreasureChestComponent* TreasureChest,
	ARobotPlayerState* Picker, const int32 RequestId)
{
	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UTreasureChestSubsystem* ChestSubsystem = GameInstance
		? GameInstance->GetSubsystem<UTreasureChestSubsystem>() : nullptr;
	if (!HasAuthority() || !World || !IsValid(TreasureChest) || !IsValid(Picker) || !ChestSubsystem
		|| !CanPerformGameplayActions() || !Picker->CanPerformGameplayActions()
		|| !TreasureChest->Server_IsInitialized()
		|| !TreasureChest->Server_IsWithinAccessRange(Picker->GetPawn()))
	{
		return false;
	}
	if (HasActiveRewardRead())
	{
		return false;
	}

	const FString ChestId = TreasureChest->GetTreasureChestId();
	if (!ChestSubsystem->BeginRewardReadLock(ChestId))
	{
		return false;
	}

	TArray<FItemData> Items;
	TreasureChest->Server_GetItems(Items);
	Items.Sort([](const FItemData& A, const FItemData& B) { return A.Slot < B.Slot; });

	FTreasureChestRewardReadSession Session;
	Session.RequestId = RequestId;
	Session.OwnerController = this;
	Session.TreasureChest = TreasureChest;
	Session.Picker = Picker;
	Session.ContainerLockKey = ChestId;
	for (const FItemData& Item : Items)
	{
		if (Item.ItemId.IsEmpty() || Item.Count <= 0)
		{
			continue;
		}
		FTreasureChestRewardReadEntry Entry;
		Entry.Slot = Item.Slot;
		Entry.Count = Item.Count;
		Entry.ItemId = Item.ItemId;
		Entry.DurationSeconds = ChestSubsystem->GetRewardReadSecondsByItemId(Item.ItemId);
		Session.Entries.Add(MoveTemp(Entry));
	}
	if (Session.Entries.IsEmpty())
	{
		BroadcastTreasureChestRewardReadState(Session,
			ERobotTreasureChestRewardReadState::Finished, INDEX_NONE, FString(), 0.0f, 0);
		ChestSubsystem->EndRewardReadLock(ChestId);
		return true;
	}

	ActiveTreasureChestRewardReads.Add(RequestId, MoveTemp(Session));
	TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	World->GetTimerManager().SetTimer(ActiveTreasureChestRewardReads[RequestId].TimerHandle,
		[WeakThis, RequestId]()
		{
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->HandleTreasureChestRewardReadStep(RequestId);
			}
		}, TreasureChestRewardReadTickSeconds, true);
	HandleTreasureChestRewardReadStep(RequestId);
	return true;
}

bool ARobotPlayerController::StartGarbagePileRewardRead(UBaseStorageComponent* Storage,
	ARobotPlayerState* Picker, const int32 RequestId)
{
	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UPlayerStateSubsystem* StorageSubsystem = GameInstance
		? GameInstance->GetSubsystem<UPlayerStateSubsystem>() : nullptr;
	UInventorySubsystem* InventorySubsystem = GameInstance
		? GameInstance->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!HasAuthority() || !World || !IsValid(Storage) || !IsValid(Picker) || !StorageSubsystem
		|| !InventorySubsystem || !CanPerformGameplayActions() || !Picker->CanPerformGameplayActions()
		|| !Storage->Server_IsInitialized() || !Storage->Server_IsWithinAccessRange(Picker->GetPawn())
		|| !IsValid(Storage->GetOwner()) || !Storage->GetOwner()->IsA<AGarbagePileBuilding>())
	{
		return false;
	}
	if (HasActiveRewardRead())
	{
		return false;
	}
	if (!StorageSubsystem->BeginRewardReadLock(Storage))
	{
		return false;
	}

	TArray<FItemData> Items;
	Storage->Server_GetItems(Items);
	Items.Sort([](const FItemData& A, const FItemData& B) { return A.Slot < B.Slot; });

	FTreasureChestRewardReadSession Session;
	Session.RequestId = RequestId;
	Session.OwnerController = this;
	Session.GarbagePileStorage = Storage;
	Session.Picker = Picker;
	Session.bGarbagePileRewardRead = true;
	Session.ContainerLockKey = StorageSubsystem->GetRewardReadLockKey(Storage);
	for (const FItemData& Item : Items)
	{
		if (Item.ItemId.IsEmpty() || Item.Count <= 0)
		{
			continue;
		}
		FTreasureChestRewardReadEntry Entry;
		Entry.Slot = Item.Slot;
		Entry.Count = Item.Count;
		Entry.ItemId = Item.ItemId;
		Entry.DurationSeconds = InventorySubsystem->GetRewardReadSecondsByItemId(Item.ItemId);
		Session.Entries.Add(MoveTemp(Entry));
	}
	if (Session.Entries.IsEmpty())
	{
		BroadcastTreasureChestRewardReadState(Session,
			ERobotTreasureChestRewardReadState::Finished, INDEX_NONE, FString(), 0.0f, 0);
		StorageSubsystem->EndRewardReadLock(Storage);
		return true;
	}

	ActiveTreasureChestRewardReads.Add(RequestId, MoveTemp(Session));
	TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	World->GetTimerManager().SetTimer(ActiveTreasureChestRewardReads[RequestId].TimerHandle,
		[WeakThis, RequestId]()
		{
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->HandleTreasureChestRewardReadStep(RequestId);
			}
		}, TreasureChestRewardReadTickSeconds, true);
	HandleTreasureChestRewardReadStep(RequestId);
	return true;
}

bool ARobotPlayerController::HasActiveRewardRead() const
{
	if (bRewardReadOpenPending)
	{
		return true;
	}
	for (const TPair<int32, FTreasureChestRewardReadSession>& Pair : ActiveTreasureChestRewardReads)
	{
		if (Pair.Value.OwnerController.Get() == this)
		{
			return true;
		}
	}
	return false;
}

void ARobotPlayerController::CancelExistingRewardReads()
{
	TArray<int32> ExistingSessionIds;
	for (const TPair<int32, FTreasureChestRewardReadSession>& Pair : ActiveTreasureChestRewardReads)
	{
		if (Pair.Value.OwnerController.Get() == this)
		{
			ExistingSessionIds.Add(Pair.Key);
		}
	}
	for (const int32 ExistingSessionId : ExistingSessionIds)
	{
		StopTreasureChestRewardRead(ExistingSessionId, ERobotTreasureChestRewardReadState::Cancelled, true, true);
	}
}

void ARobotPlayerController::HandleTreasureChestRewardReadStep(const int32 RequestId)
{
	FTreasureChestRewardReadSession* Session = ActiveTreasureChestRewardReads.Find(RequestId);
	if (!Session || Session->OwnerController.Get() != this)
	{
		return;
	}
	if (Session->bAuthorizationPending)
	{
		return;
	}
	if (IsTreasureChestRewardReadOwnerDead(*Session))
	{
		StopTreasureChestRewardRead(RequestId, ERobotTreasureChestRewardReadState::Cancelled, true, true);
		return;
	}
	const bool bContainerValid = Session->bGarbagePileRewardRead
		? Session->GarbagePileStorage.IsValid() : Session->TreasureChest.IsValid();
	if (!bContainerValid || !Session->Picker.IsValid())
	{
		StopTreasureChestRewardRead(RequestId, ERobotTreasureChestRewardReadState::Failed, true, true);
		return;
	}
	ARobotPlayerState* Picker = Session->Picker.Get();
	APawn* PickerPawn = Picker ? Picker->GetPawn() : nullptr;
	const bool bStillInRange = PickerPawn && (Session->bGarbagePileRewardRead
		? Session->GarbagePileStorage->Server_IsWithinAccessRange(PickerPawn)
		: Session->TreasureChest->Server_IsWithinAccessRange(PickerPawn));
	if (!CanPerformGameplayActions() || !Picker->CanPerformGameplayActions() || !bStillInRange)
	{
		StopTreasureChestRewardRead(RequestId, ERobotTreasureChestRewardReadState::Cancelled, true, true);
		return;
	}

	if (Session->CurrentIndex == INDEX_NONE)
	{
		if (Session->Entries.IsEmpty())
		{
			FinishTreasureChestRewardRead(RequestId);
			return;
		}
		Session->CurrentIndex = 0;
		Session->ElapsedSeconds = 0.0f;
		Session->CurrentDurationSeconds = Session->Entries[0].DurationSeconds;
		BroadcastTreasureChestRewardReadState(*Session, ERobotTreasureChestRewardReadState::Started,
			Session->Entries[0].Slot, Session->Entries[0].ItemId, Session->Entries[0].DurationSeconds,
			Session->Entries.Num() - 1);
		if (Session->CurrentDurationSeconds > KINDA_SMALL_NUMBER)
		{
			return;
		}
	}

	while (Session->Entries.IsValidIndex(Session->CurrentIndex))
	{
		const FTreasureChestRewardReadEntry Entry = Session->Entries[Session->CurrentIndex];
		if (Entry.DurationSeconds > KINDA_SMALL_NUMBER)
		{
			Session->ElapsedSeconds += TreasureChestRewardReadTickSeconds;
			if (Session->ElapsedSeconds + KINDA_SMALL_NUMBER < Entry.DurationSeconds)
			{
				return;
			}
		}

		BroadcastTreasureChestRewardReadState(*Session, ERobotTreasureChestRewardReadState::ItemCompleted,
			Entry.Slot, Entry.ItemId, Entry.DurationSeconds,
			Session->Entries.Num() - Session->CurrentIndex - 1);
		++Session->CurrentIndex;
		if (!Session->Entries.IsValidIndex(Session->CurrentIndex))
		{
			FinishTreasureChestRewardRead(RequestId);
			return;
		}
		Session->ElapsedSeconds = 0.0f;
		Session->CurrentDurationSeconds = Session->Entries[Session->CurrentIndex].DurationSeconds;
		BroadcastTreasureChestRewardReadState(*Session, ERobotTreasureChestRewardReadState::Started,
			Session->Entries[Session->CurrentIndex].Slot, Session->Entries[Session->CurrentIndex].ItemId,
			Session->Entries[Session->CurrentIndex].DurationSeconds,
			Session->Entries.Num() - Session->CurrentIndex - 1);
		if (Session->CurrentDurationSeconds > KINDA_SMALL_NUMBER)
		{
			return;
		}
	}
}

void ARobotPlayerController::FinishTreasureChestRewardRead(const int32 RequestId)
{
	FTreasureChestRewardReadSession* Session = ActiveTreasureChestRewardReads.Find(RequestId);
	if (!Session || Session->OwnerController.Get() != this || !Session->Picker.IsValid()
		|| Session->bAuthorizationPending)
	{
		return;
	}
	Session->bAuthorizationPending = true;
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(Session->TimerHandle);
	}
	UGameInstance* GameInstance = GetGameInstance();
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	const FRobotWriteSaveCallback Completion = [WeakThis, RequestId](const bool bAuthorized)
	{
		if (ARobotPlayerController* Controller = WeakThis.Get();
			Controller && Controller->ActiveTreasureChestRewardReads.Contains(RequestId))
		{
			Controller->StopTreasureChestRewardRead(RequestId,
				bAuthorized ? ERobotTreasureChestRewardReadState::Finished
				: ERobotTreasureChestRewardReadState::Failed, true, true);
		}
	};
	if (Session->bGarbagePileRewardRead)
	{
		if (UPlayerStateSubsystem* StorageSubsystem = GameInstance
			? GameInstance->GetSubsystem<UPlayerStateSubsystem>() : nullptr)
		{
			StorageSubsystem->CompleteRewardRead(
				Session->GarbagePileStorage.Get(), Session->Picker->GetUniqueId(), Completion);
			return;
		}
	}
	else if (UTreasureChestSubsystem* ChestSubsystem = GameInstance
		? GameInstance->GetSubsystem<UTreasureChestSubsystem>() : nullptr)
	{
		ChestSubsystem->CompleteRewardRead(
			Session->ContainerLockKey, Session->Picker->GetUniqueId(), Completion);
		return;
	}
	Completion(false);
}

void ARobotPlayerController::StopTreasureChestRewardRead(const int32 RequestId,
	const ERobotTreasureChestRewardReadState EndState, const bool bBroadcastEndState, const bool bUnlockChest)
{
	FTreasureChestRewardReadSession SessionCopy;
	if (FTreasureChestRewardReadSession* Session = ActiveTreasureChestRewardReads.Find(RequestId))
	{
		SessionCopy = *Session;
		if (bUnlockChest)
		{
			if (UWorld* World = GetWorld())
			{
				if (UGameInstance* GameInstance = World->GetGameInstance())
				{
					if (Session->bGarbagePileRewardRead && Session->GarbagePileStorage.IsValid())
					{
						if (UPlayerStateSubsystem* StorageSubsystem =
							GameInstance->GetSubsystem<UPlayerStateSubsystem>())
						{
							StorageSubsystem->EndRewardReadLockByKey(Session->ContainerLockKey);
						}
					}
					else if (Session->bGarbagePileRewardRead)
					{
						if (UPlayerStateSubsystem* StorageSubsystem =
							GameInstance->GetSubsystem<UPlayerStateSubsystem>())
						{
							StorageSubsystem->EndRewardReadLockByKey(Session->ContainerLockKey);
						}
					}
					else
					{
						if (UTreasureChestSubsystem* ChestSubsystem =
							GameInstance->GetSubsystem<UTreasureChestSubsystem>())
						{
							ChestSubsystem->EndRewardReadLock(Session->ContainerLockKey);
						}
					}
				}
			}
		}
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(Session->TimerHandle);
		}
		ActiveTreasureChestRewardReads.Remove(RequestId);
	}
	if (!bBroadcastEndState || SessionCopy.RequestId == INDEX_NONE)
	{
		return;
	}
	int32 Slot = INDEX_NONE;
	FString ItemId;
	float DurationSeconds = 0.0f;
	int32 RemainingCount = 0;
	if (SessionCopy.Entries.IsValidIndex(SessionCopy.CurrentIndex))
	{
		const FTreasureChestRewardReadEntry& Entry = SessionCopy.Entries[SessionCopy.CurrentIndex];
		Slot = Entry.Slot;
		ItemId = Entry.ItemId;
		DurationSeconds = Entry.DurationSeconds;
		RemainingCount = SessionCopy.Entries.Num() - SessionCopy.CurrentIndex - 1;
	}
	BroadcastTreasureChestRewardReadState(SessionCopy, EndState, Slot, ItemId, DurationSeconds, RemainingCount);
}

bool ARobotPlayerController::IsTreasureChestRewardReadOwnerDead(
	const FTreasureChestRewardReadSession& Session) const
{
	const ARobotPlayerState* Picker = Session.Picker.Get();
	const URobotAbilitySystemComponent* AbilitySystem = Picker
		? Picker->GetRobotAbilitySystemComponent() : nullptr;
	if (!AbilitySystem)
	{
		return false;
	}
	const ERobotDeathState DeathState = AbilitySystem->DeathState;
	return DeathState != ERobotDeathState::Alive && DeathState != ERobotDeathState::Immortal;
}

void ARobotPlayerController::BroadcastTreasureChestRewardReadState(
	const FTreasureChestRewardReadSession& Session, const ERobotTreasureChestRewardReadState State,
	const int32 Slot, const FString& ItemId, const float DurationSeconds, const int32 RemainingCount)
{
	Client_TreasureChestRewardReadState(Session.RequestId, State,
		GetRewardReadContainerActor(Session), Slot, ItemId, DurationSeconds, RemainingCount);
}

void ARobotPlayerController::Req_StartCraftingOnServer_Implementation(AActor* BuildingActor,
	const FString& RecipeId, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Crafting)
		&& Crafting->Server_StartCrafting(RobotPlayerState, RecipeId);
	Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Start,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		BuildingActor, RecipeId, INDEX_NONE, 0);
}

void ARobotPlayerController::Req_CancelCraftingOnServer_Implementation(AActor* BuildingActor,
	const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Crafting)
		&& Crafting->Server_CancelCrafting(RobotPlayerState);
	Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Cancel,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		BuildingActor, FString(), INDEX_NONE, 0);
}

void ARobotPlayerController::Req_TakeCraftingItemOnServer_Implementation(AActor* BuildingActor,
	const int32 CraftingSlot, const int64 Count, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Crafting)
		&& Crafting->Server_TakeItem(RobotPlayerState, CraftingSlot, Count);
	Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Take,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		BuildingActor, FString(), CraftingSlot, Count);
}

void ARobotPlayerController::Req_PutCraftingItemOnServer_Implementation(AActor* BuildingActor,
	const int32 InventorySlot, const int32 CraftingSlot, const int64 Count, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCraftingComponent* Crafting = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCraftingComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Crafting)
		&& Crafting->Server_PutItem(RobotPlayerState, InventorySlot, CraftingSlot, Count);
	Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Put,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		BuildingActor, FString(), CraftingSlot, Count);
}

void ARobotPlayerController::Req_StartBuildingRecyclingOnServer_Implementation(AActor* BuildingActor,
	const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UBuildingRecyclerComponent* Recycler = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UBuildingRecyclerComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Recycler)
		&& Recycler->Server_StartRecycling(RobotPlayerState);
	Client_BuildingRecycleResult(RequestId, bAccepted, BuildingActor);
}

void ARobotPlayerController::Client_BuildingRecycleResult_Implementation(const int32 RequestId,
	const bool bAccepted, AActor* BuildingActor)
{
	OnBuildingRecycleResult.Broadcast(RequestId, bAccepted, BuildingActor);
	if (!bAccepted)
	{
		NotifyClientPrompt(TEXT("BuildingRecycler.ServerValidationFailed"),
			NSLOCTEXT("RobotPrompt", "BuildingRecyclerServerStartFailed",
				"回收请求被服务器拒绝：仓库内容、配方、空间或设施状态已变化。"),
			ERobotPromptSeverity::Warning, RequestId);
	}
}

void ARobotPlayerController::Req_StartBuildingRepairOnServer_Implementation(AActor* BuildingActor,
	const TArray<FBuildingRepairItemRequest>& Requests, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UBuildingManagerSubsystem* BuildingManager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	ABaseBuilding* Building = Cast<ABaseBuilding>(BuildingActor);
	if (!CanPerformGameplayActions() || !IsValid(RobotPlayerState) || !BuildingManager || !Building
		|| !Building->IsWithinRepairAccessRange(RobotPlayerState->GetPawn()))
	{
		Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Start,
			ERobotContainerRequestResult::ServerRejected, BuildingActor, TEXT("BuildingRepair"), INDEX_NONE, 0);
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	BuildingManager->Server_StartBuildingRepair(RobotPlayerState->GetUniqueId(), Building, Requests,
		[WeakThis, RequestId, BuildingActor](const bool bAccepted)
		{
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Start,
					bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
					BuildingActor, TEXT("BuildingRepair"), INDEX_NONE, 0);
			}
		});
}
void ARobotPlayerController::Req_StartCoreRepairOnServer_Implementation(AActor* BuildingActor,
	const int32 CoreSlot, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCoreRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreRepairComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Repair)
		&& Repair->Server_StartCoreRepair(RobotPlayerState, CoreSlot);
	Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Start,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		BuildingActor, RobotRepairTags::RepairType_CoreItem.GetTag().ToString(), CoreSlot, 1);
}

void ARobotPlayerController::Req_EquipMechanicalCoreOnServer_Implementation(AActor* BuildingActor,
	const FString& CoreItemId, const int32 PreferredSlot, const int32 RequestId)
{
	ARobotPlayerState* RobotState = GetRobotPlayerState();
	UCoreRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreRepairComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotState) && IsValid(Repair)
		&& Repair->Server_EquipCore(RobotState, CoreItemId, PreferredSlot);
	if (!bAccepted)
	{
		NotifyClientPrompt(TEXT("MechanicalCore.EquipRejected"),
			NSLOCTEXT("RobotPrompt", "MechanicalCoreStationEquipRejected",
				"无法通过维修台安装核心：请检查距离、背包、槽位和维修台状态。"),
			ERobotPromptSeverity::Warning, RequestId);
	}
}

void ARobotPlayerController::Req_UnequipMechanicalCoreOnServer_Implementation(AActor* BuildingActor,
	const int32 CoreSlot, const int32 RequestId)
{
	ARobotPlayerState* RobotState = GetRobotPlayerState();
	UCoreRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreRepairComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotState) && IsValid(Repair)
		&& Repair->Server_UnequipCore(RobotState, CoreSlot);
	if (!bAccepted)
	{
		NotifyClientPrompt(TEXT("MechanicalCore.UnequipRejected"),
			NSLOCTEXT("RobotPrompt", "MechanicalCoreStationUnequipRejected",
				"无法通过维修台卸载核心：请检查距离、槽位、背包和维修台状态。"),
			ERobotPromptSeverity::Warning, RequestId);
	}
}

void ARobotPlayerController::Req_StartPlayerAttributeRepairOnServer_Implementation(AActor* BuildingActor,
	const FGameplayTag Attribute, const int64 MaterialCount, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UPlayerAttributeRepairComponent* Repair = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UPlayerAttributeRepairComponent>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && IsValid(RobotPlayerState) && IsValid(Repair)
		&& Repair->Server_StartPlayerAttributeRepair(RobotPlayerState, Attribute, MaterialCount);
	Client_CraftingRequestResult(RequestId, ERobotCraftingOperation::Start,
		bAccepted ? ERobotContainerRequestResult::Accepted : ERobotContainerRequestResult::ServerRejected,
		BuildingActor, Attribute.ToString(), INDEX_NONE, MaterialCount);
}

void ARobotPlayerController::Req_UpgradeTalentOnServer_Implementation(AActor* BuildingActor,
	const FGameplayTag Node, const int32 RequestId)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UTalentBuildingComponent* TalentBuilding = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UTalentBuildingComponent>() : nullptr;
	int32 TargetLevel = INDEX_NONE;
	const ETalentTreeRequestResult Result = CanPerformGameplayActions()
		&& RobotPlayerState && TalentBuilding
		? TalentBuilding->Server_UpgradeTalent(RobotPlayerState, Node, RequestId, TargetLevel)
		: ETalentTreeRequestResult::ServerRejected;
	if (URobotTalentTreeComponent* TalentTree = RobotPlayerState
		? RobotPlayerState->GetTalentTreeComponent() : nullptr)
	{
		TalentTree->Client_TalentTreeRequestResult(RequestId, Node, TargetLevel, Result);
	}
}

void ARobotPlayerController::Req_LearnCoreBlueprintOnServer_Implementation(AActor* BuildingActor,
	const int32 InventorySlot)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCoreCraftingComponent* Workbench = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreCraftingComponent>() : nullptr;
	UCoreBlueprintSubsystem* BlueprintSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCoreBlueprintSubsystem>() : nullptr;
	if (!CanPerformGameplayActions() || !RobotPlayerState || !Workbench || !BlueprintSubsystem)
	{
		Client_CoreBlueprintResult(false, FString(), TArray<FString>());
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	BlueprintSubsystem->Server_LearnBlueprint(RobotPlayerState, Workbench, InventorySlot,
		[WeakThis](const bool bSucceeded, const FString& BlueprintItemId)
	{
		ARobotPlayerController* Controller = WeakThis.Get();
		ARobotPlayerState* State = Controller ? Controller->GetRobotPlayerState() : nullptr;
		UCoreBlueprintSubsystem* Subsystem = Controller && Controller->GetGameInstance()
			? Controller->GetGameInstance()->GetSubsystem<UCoreBlueprintSubsystem>() : nullptr;
		TArray<FString> Unlocked;
		if (Subsystem && State) Subsystem->GetUnlockedBlueprints(State->GetUniqueId(), Unlocked);
		if (Controller) Controller->Client_CoreBlueprintResult(bSucceeded, BlueprintItemId, Unlocked);
	});
}

void ARobotPlayerController::Req_QueryCoreBlueprintsOnServer_Implementation(AActor* BuildingActor)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCoreCraftingComponent* Workbench = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCoreCraftingComponent>() : nullptr;
	UCoreBlueprintSubsystem* Subsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCoreBlueprintSubsystem>() : nullptr;
	TArray<FString> Unlocked;
	const bool bAccepted = CanPerformGameplayActions() && RobotPlayerState && Workbench && Subsystem
		&& Workbench->Server_IsWithinAccessRange(GetPawn());
	if (bAccepted) Subsystem->GetUnlockedBlueprints(RobotPlayerState->GetUniqueId(), Unlocked);
	Client_CoreBlueprintResult(bAccepted, FString(), Unlocked);
}

void ARobotPlayerController::Req_SubmitCodexItemOnServer_Implementation(AActor* BuildingActor,
	const int32 InventorySlot)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCodexBuildingComponent* Codex = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	UCodexSubsystem* Subsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCodexSubsystem>() : nullptr;
	if (!CanPerformGameplayActions() || !RobotPlayerState || !Codex || !Subsystem)
	{
		Client_CodexOperationResult(false, FString(), false);
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	Subsystem->Server_SubmitItem(RobotPlayerState, Codex, InventorySlot,
		[WeakThis](const bool bSucceeded, const FString& ItemId)
	{
		if (ARobotPlayerController* Controller = WeakThis.Get())
		{
			Controller->Client_CodexOperationResult(bSucceeded, ItemId, false);
		}
	});
}

void ARobotPlayerController::Req_RemoveCodexItemOnServer_Implementation(AActor* BuildingActor,
	const FString& ItemId, const int32 InventorySlot)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UCodexBuildingComponent* Codex = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	UCodexSubsystem* Subsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UCodexSubsystem>() : nullptr;
	if (!CanPerformGameplayActions() || !RobotPlayerState || !Codex || !Subsystem)
	{
		Client_CodexOperationResult(false, ItemId, true);
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	Subsystem->Server_RemoveItem(RobotPlayerState, Codex, ItemId, InventorySlot,
		[WeakThis](const bool bSucceeded, const FString& RemovedItemId)
	{
		if (ARobotPlayerController* Controller = WeakThis.Get())
		{
			Controller->Client_CodexOperationResult(bSucceeded, RemovedItemId, true);
		}
	});
}

void ARobotPlayerController::Req_QueryCodexPlayersOnServer_Implementation(AActor* BuildingActor, const int32 PlayerOffset, const int32 PlayerLimit)
{
	UCodexBuildingComponent* Codex = IsValid(BuildingActor) ? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	UCodexSubsystem* Subsystem = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCodexSubsystem>() : nullptr;
	FCodexPlayerPage Page;
	const bool bSucceeded = CanPerformGameplayActions() && Codex && Subsystem && Codex->Server_IsWithinAccessRange(GetPawn()) && Subsystem->GetWorldPlayerPage(PlayerOffset, PlayerLimit, Page);
	Client_CodexPlayerPageResult(bSucceeded, Page);
}

void ARobotPlayerController::Req_QueryCodexEntriesOnServer_Implementation(AActor* BuildingActor, const FString& TargetUserKey, const int32 EntryOffset, const int32 EntryLimit)
{
	UCodexBuildingComponent* Codex = IsValid(BuildingActor) ? BuildingActor->GetComponentByClass<UCodexBuildingComponent>() : nullptr;
	UCodexSubsystem* Subsystem = GetGameInstance() ? GetGameInstance()->GetSubsystem<UCodexSubsystem>() : nullptr;
	FCodexEntryPage Page;
	if (CanPerformGameplayActions() && Codex && Subsystem && Codex->Server_IsWithinAccessRange(GetPawn()) && !TargetUserKey.IsEmpty() && TargetUserKey.Len() <= 256)
	{
		Subsystem->GetPlayerEntryPage(TargetUserKey, EntryOffset, EntryLimit, Page);
	}
	Client_CodexEntryPageResult(Page);
}

void ARobotPlayerController::Req_SelectMiningMineralOnServer_Implementation(AActor* BuildingActor,
	const FName MineralType)
{
	UMiningBuildingComponent* Mining = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UMiningBuildingComponent>() : nullptr;
	UMiningSubsystem* Subsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMiningSubsystem>() : nullptr;
	const bool bAccepted = CanPerformGameplayActions() && Mining && Subsystem
		&& Mining->Server_IsWithinAccessRange(GetPawn())
		&& Subsystem->Server_SelectMineral(Mining, MineralType);
	Client_MiningOperationResult(bAccepted, MineralType, 0);
}

void ARobotPlayerController::Req_ClaimMiningOutputOnServer_Implementation(AActor* BuildingActor,
	const int32 InventorySlot)
{
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	UMiningBuildingComponent* Mining = IsValid(BuildingActor)
		? BuildingActor->GetComponentByClass<UMiningBuildingComponent>() : nullptr;
	UMiningSubsystem* Subsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMiningSubsystem>() : nullptr;
	if (!CanPerformGameplayActions() || !RobotPlayerState || !Mining || !Subsystem)
	{
		Client_MiningOperationResult(false, NAME_None, 0);
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	Subsystem->Server_ClaimMinerals(RobotPlayerState, Mining, InventorySlot,
		[WeakThis](const bool bSucceeded, const FName MineralType, const int64 ItemCount)
	{
		if (ARobotPlayerController* Controller = WeakThis.Get())
		{
			Controller->Client_MiningOperationResult(bSucceeded, MineralType, ItemCount);
		}
	});
}

void ARobotPlayerController::Req_PlantSeedOnServer_Implementation(AActor* BuildingActor,const int32 Slot)
{
	ARobotPlayerState* P=GetRobotPlayerState(); UPlantingBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<UPlantingBuildingComponent>():nullptr; UPlantingSubsystem* S=GetGameInstance()?GetGameInstance()->GetSubsystem<UPlantingSubsystem>():nullptr;
	if(!CanPerformGameplayActions()||!P||!C||!S||!C->Server_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return;}
	S->Server_Plant(P,C,Slot,[this](EPlantingOperationResult R,const FString& I,int64 N){Client_PlantingOperationResult(R,I,N);});
}
void ARobotPlayerController::Req_UsePlantAcceleratorOnServer_Implementation(AActor* BuildingActor,const int32 Slot)
{
	ARobotPlayerState* P=GetRobotPlayerState(); UPlantingBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<UPlantingBuildingComponent>():nullptr; UPlantingSubsystem* S=GetGameInstance()?GetGameInstance()->GetSubsystem<UPlantingSubsystem>():nullptr;
	if(!CanPerformGameplayActions()||!P||!C||!S||!C->Server_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return;}
	S->Server_UseAccelerator(P,C,Slot,[this](EPlantingOperationResult R,const FString& I,int64 N){Client_PlantingOperationResult(R,I,N);});
}
void ARobotPlayerController::Req_HarvestPlantOnServer_Implementation(AActor* BuildingActor,const int32 Slot)
{
	ARobotPlayerState* P=GetRobotPlayerState(); UPlantingBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<UPlantingBuildingComponent>():nullptr; UPlantingSubsystem* S=GetGameInstance()?GetGameInstance()->GetSubsystem<UPlantingSubsystem>():nullptr;
	if(!CanPerformGameplayActions()||!P||!C||!S||!C->Server_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return;}
	S->Server_Harvest(P,C,Slot,[this](EPlantingOperationResult R,const FString& I,int64 N){Client_PlantingOperationResult(R,I,N);});
}
void ARobotPlayerController::Req_PutHybridSeedOnServer_Implementation(AActor* BuildingActor,const int32 Slot,const int32 HybridSlot)
{
	ARobotPlayerState* P=GetRobotPlayerState(); USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr; UPlantingSubsystem* S=GetGameInstance()?GetGameInstance()->GetSubsystem<UPlantingSubsystem>():nullptr;
	if(!CanPerformGameplayActions()||!P||!C||!S||!C->Server_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return;}
	S->Server_PutHybridSeed(P,C,Slot,HybridSlot,[this](EPlantingOperationResult R,const FString& I,int64 N){Client_PlantingOperationResult(R,I,N);});
}
void ARobotPlayerController::Req_TakeHybridSeedOnServer_Implementation(AActor* BuildingActor,const int32 HybridSlot,const int32 Slot)
{
	ARobotPlayerState* P=GetRobotPlayerState(); USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr; UPlantingSubsystem* S=GetGameInstance()?GetGameInstance()->GetSubsystem<UPlantingSubsystem>():nullptr;
	if(!CanPerformGameplayActions()||!P||!C||!S||!C->Server_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return;}
	S->Server_TakeHybridSeed(P,C,HybridSlot,Slot,[this](EPlantingOperationResult R,const FString& I,int64 N){Client_PlantingOperationResult(R,I,N);});
}
void ARobotPlayerController::Req_StartSeedHybridOnServer_Implementation(AActor* BuildingActor){USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr;UPlantingSubsystem* S=GetGameInstance()?GetGameInstance()->GetSubsystem<UPlantingSubsystem>():nullptr;const EPlantingOperationResult R=CanPerformGameplayActions()&&C&&S&&C->Server_IsWithinAccessRange(GetPawn())?S->Server_StartHybrid(C):EPlantingOperationResult::Invalid;Client_PlantingOperationResult(R,FString(),0);}
void ARobotPlayerController::Req_CollectSeedHybridOnServer_Implementation(AActor* BuildingActor,const int32 Slot)
{
	ARobotPlayerState* P=GetRobotPlayerState(); USeedHybridBuildingComponent* C=IsValid(BuildingActor)?BuildingActor->GetComponentByClass<USeedHybridBuildingComponent>():nullptr; UPlantingSubsystem* S=GetGameInstance()?GetGameInstance()->GetSubsystem<UPlantingSubsystem>():nullptr;
	if(!CanPerformGameplayActions()||!P||!C||!S||!C->Server_IsWithinAccessRange(GetPawn())){Client_PlantingOperationResult(EPlantingOperationResult::Invalid,FString(),0);return;}
	S->Server_CollectHybrid(P,C,Slot,[this](EPlantingOperationResult R,const FString& I,int64 N){Client_PlantingOperationResult(R,I,N);});
}

void ARobotPlayerController::Req_OpenShopOnServer_Implementation(AActor* ShopNPCActor)
{
	UShopNPCInteractionComponent* ShopInteraction = IsValid(ShopNPCActor)
		? ShopNPCActor->GetComponentByClass<UShopNPCInteractionComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	if (CanPerformGameplayActions() && ShopInteraction && RobotPlayerState)
	{
		if (ShopInteraction->Server_Authorize(RobotPlayerState))
		{
			return;
		}
	}
	NotifyClientPrompt(TEXT("Shop.ServerRejected"),
		NSLOCTEXT("RobotPrompt", "ShopServerRejected", "服务器拒绝打开商店：交互目标或角色状态已变化。"));
}

void ARobotPlayerController::Req_OpenBankOnServer_Implementation(AActor* BankNPCActor)
{
	UBankNPCInteractionComponent* BankInteraction = IsValid(BankNPCActor)
		? BankNPCActor->GetComponentByClass<UBankNPCInteractionComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	if (CanPerformGameplayActions() && BankInteraction && RobotPlayerState
		&& BankInteraction->Server_Authorize(RobotPlayerState))
	{
		return;
	}
	NotifyClientPrompt(TEXT("Bank.ServerRejected"),
		NSLOCTEXT("RobotPrompt", "BankServerRejected", "服务器拒绝打开银行：交互目标或角色状态已变化。"));
}

void ARobotPlayerController::Req_InteractHarvestResourceOnServer_Implementation(AActor* ResourceActor)
{
	UHarvestResourceComponent* Resource = IsValid(ResourceActor)
		? ResourceActor->GetComponentByClass<UHarvestResourceComponent>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	if (CanPerformGameplayActions() && Resource && RobotPlayerState)
	{
		if (Resource->Server_GrantToPlayer(RobotPlayerState))
		{
			return;
		}
	}
	NotifyClientPrompt(TEXT("Harvest.ServerRejected"),
		NSLOCTEXT("RobotPrompt", "HarvestServerRejected", "服务器拒绝采集：资源或角色状态已变化。"));
}

void ARobotPlayerController::Req_StartDialogueOnServer_Implementation(AActor* DialogueActor,
	const int32 RequestId)
{
	UDialogueSubsystem* Dialogue = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UDialogueSubsystem>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	const UDialogueInteractionComponent* Interaction = IsValid(DialogueActor)
		? DialogueActor->GetComponentByClass<UDialogueInteractionComponent>() : nullptr;
	if (!Dialogue || !RobotPlayerState || !CanPerformGameplayActions())
	{
		Client_DialogueRequestResult(RequestId, EDialogueRequestResult::NotReady,
			FDialogueNodeView(), TArray<FDialogueEndEvent>());
		return;
	}
	if (!Interaction || !Interaction->Server_CanStart(GetPawn()))
	{
		Client_DialogueRequestResult(RequestId, EDialogueRequestResult::ConditionsNotMet,
			FDialogueNodeView(), TArray<FDialogueEndEvent>());
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	Dialogue->Server_StartByGroup(RobotPlayerState, Interaction->GetGroupId(),
		[WeakThis, RequestId](const EDialogueRequestResult Result, const FDialogueNodeView& Node,
			const TArray<FDialogueEndEvent>& EndEvents)
		{
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->Client_DialogueRequestResult(RequestId, Result, Node, EndEvents);
			}
		});
}

void ARobotPlayerController::Req_AdvanceDialogueOnServer_Implementation(const int32 RequestId)
{
	UDialogueSubsystem* Dialogue = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UDialogueSubsystem>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	if (!Dialogue || !RobotPlayerState)
	{
		Client_DialogueRequestResult(RequestId, EDialogueRequestResult::NotReady,
			FDialogueNodeView(), TArray<FDialogueEndEvent>());
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	Dialogue->Server_Advance(RobotPlayerState,
		[WeakThis, RequestId](const EDialogueRequestResult Result, const FDialogueNodeView& Node,
			const TArray<FDialogueEndEvent>& EndEvents)
		{
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->Client_DialogueRequestResult(RequestId, Result, Node, EndEvents);
			}
		});
}

void ARobotPlayerController::Req_SelectDialogueOptionOnServer_Implementation(const FName OptionId,
	const int32 RequestId)
{
	UDialogueSubsystem* Dialogue = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UDialogueSubsystem>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	if (!Dialogue || !RobotPlayerState)
	{
		Client_DialogueRequestResult(RequestId, EDialogueRequestResult::NotReady,
			FDialogueNodeView(), TArray<FDialogueEndEvent>());
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	Dialogue->Server_SelectOption(RobotPlayerState, OptionId,
		[WeakThis, RequestId](const EDialogueRequestResult Result, const FDialogueNodeView& Node,
			const TArray<FDialogueEndEvent>& EndEvents)
		{
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->Client_DialogueRequestResult(RequestId, Result, Node, EndEvents);
			}
		});
}

void ARobotPlayerController::Req_EndDialogueOnServer_Implementation(const int32 RequestId)
{
	UDialogueSubsystem* Dialogue = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UDialogueSubsystem>() : nullptr;
	ARobotPlayerState* RobotPlayerState = GetRobotPlayerState();
	if (!Dialogue || !RobotPlayerState)
	{
		Client_DialogueRequestResult(RequestId, EDialogueRequestResult::NotReady,
			FDialogueNodeView(), TArray<FDialogueEndEvent>());
		return;
	}
	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	Dialogue->Server_End(RobotPlayerState,
		[WeakThis, RequestId](const EDialogueRequestResult Result, const FDialogueNodeView& Node,
			const TArray<FDialogueEndEvent>& EndEvents)
		{
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->Client_DialogueRequestResult(RequestId, Result, Node, EndEvents);
			}
		});
}

void ARobotPlayerController::Client_DialogueRequestResult_Implementation(const int32 RequestId,
	const EDialogueRequestResult Result, const FDialogueNodeView& Node,
	const TArray<FDialogueEndEvent>& EndEvents)
{
	if (UWorld* World = GetWorld()) World->GetTimerManager().ClearTimer(DialogueAutoAdvanceTimer);
	const FName EndingDialogueId = Node.DialogueId.IsNone() ? ActiveDialogueId : Node.DialogueId;
	if (Result == EDialogueRequestResult::Succeeded || Result == EDialogueRequestResult::Completed)
	{
		ActiveDialogueId = Node.DialogueId;
		ActiveDialogueNodeId = Node.NodeId;
		ActiveDialogueNode = Node;
	}
	OnDialogueRequestResult.Broadcast(RequestId, Result, Node);
	if (Result != EDialogueRequestResult::Succeeded
		&& Result != EDialogueRequestResult::Completed
		&& Result != EDialogueRequestResult::Cancelled)
	{
		NotifyClientPrompt(TEXT("Dialogue.RequestFailed"), GetDialogueFailureMessage(Result),
			Result == EDialogueRequestResult::Busy ? ERobotPromptSeverity::Warning
				: ERobotPromptSeverity::Error, RequestId);
		return;
	}

	if (Result == EDialogueRequestResult::Succeeded)
	{
		if (Node.AutoAdvanceSeconds > 0.0f && Node.Options.IsEmpty() && !Node.bEndNode)
		{
			GetWorldTimerManager().SetTimer(DialogueAutoAdvanceTimer, this,
				&ARobotPlayerController::HandleDialogueAutoAdvance,
				Node.AutoAdvanceSeconds, false);
		}
		return;
	}

	ActiveDialogueId = NAME_None;
	ActiveDialogueNodeId = NAME_None;
	ActiveDialogueNode = FDialogueNodeView();
	if (Result == EDialogueRequestResult::Completed)
	{
		if (UDialoguePresentationSubsystem* Presentation = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UDialoguePresentationSubsystem>() : nullptr)
		{
			Presentation->ExecuteEndEvents(this, EndEvents);
		}
		OnDialogueEnded.Broadcast(EndingDialogueId, EndEvents);
	}
}

void ARobotPlayerController::HandleDialogueAutoAdvance()
{
	if (!ActiveDialogueId.IsNone() && !ActiveDialogueNodeId.IsNone())
	{
		Req_AdvanceDialogue();
	}
}

void ARobotPlayerController::Client_ContainerRequestResult_Implementation(const int32 RequestId,
	const ERobotContainerOperation Operation, const ERobotContainerRequestResult Result,
	AActor* ContainerActor, const int32 Slot, const int64 Count)
{
	OnContainerRequestResult.Broadcast(RequestId, Operation, Result, ContainerActor, Slot, Count);
	if (Result != ERobotContainerRequestResult::Accepted)
	{
		NotifyClientPrompt(TEXT("Container.ServerRejected"),
			NSLOCTEXT("RobotPrompt", "ContainerServerRejected",
				"容器操作未完成：服务器状态已变化，请确认距离、槽位、数量和背包容量。"),
			ERobotPromptSeverity::Error, RequestId);
	}
}

void ARobotPlayerController::Client_TreasureChestRewardReadState_Implementation(const int32 RequestId,
	const ERobotTreasureChestRewardReadState State, AActor* TreasureChestActor, const int32 Slot,
	const FString& ItemId, const float DurationSeconds, const int32 RemainingCount)
{
	OnTreasureChestRewardReadState.Broadcast(RequestId, State, TreasureChestActor, Slot, ItemId,
		DurationSeconds, RemainingCount);
}

void ARobotPlayerController::Client_CraftingRequestResult_Implementation(const int32 RequestId,
	const ERobotCraftingOperation Operation, const ERobotContainerRequestResult Result,
	AActor* BuildingActor, const FString& RecipeId, const int32 Slot, const int64 Count)
{
	OnCraftingRequestResult.Broadcast(RequestId, Operation, Result, BuildingActor, RecipeId, Slot, Count);
	if (Result != ERobotContainerRequestResult::Accepted)
	{
		NotifyClientPrompt(TEXT("Crafting.ServerRejected"),
			NSLOCTEXT("RobotPrompt", "CraftingServerRejected",
				"设施操作未完成：服务器状态已变化，请重新检查材料、槽位、距离和设施状态。"),
			ERobotPromptSeverity::Error, RequestId);
	}
}

void ARobotPlayerController::Client_CoreBlueprintResult_Implementation(const bool bSucceeded,
	const FString& BlueprintItemId, const TArray<FString>& UnlockedBlueprintItemIds)
{
	OnCoreBlueprintResult.Broadcast(bSucceeded, BlueprintItemId, UnlockedBlueprintItemIds);
	if (!bSucceeded)
	{
		NotifyClientPrompt(TEXT("CoreBlueprint.OperationFailed"),
			NSLOCTEXT("RobotPrompt", "CoreBlueprintOperationFailed", "核心图纸操作失败：物品或工作台状态已变化，且未消耗图纸。"));
	}
}

void ARobotPlayerController::Client_CodexOperationResult_Implementation(const bool bSucceeded,
	const FString& ItemId, const bool bRemoved)
{
	OnCodexOperationResult.Broadcast(bSucceeded, ItemId, bRemoved);
	if (!bSucceeded)
	{
		NotifyClientPrompt(bRemoved ? TEXT("Codex.RemoveFailed") : TEXT("Codex.SubmitFailed"),
			bRemoved
				? NSLOCTEXT("RobotPrompt", "CodexRemoveFailed", "图鉴物品取回失败：条目、背包容量或存档事务未通过校验。")
				: NSLOCTEXT("RobotPrompt", "CodexSubmitFailed", "图鉴提交失败：物品、规则或存档事务未通过校验。"));
	}
}

void ARobotPlayerController::Client_CodexPlayerPageResult_Implementation(const bool bSucceeded, const FCodexPlayerPage& Page)
{
	OnCodexPlayerPageResult.Broadcast(bSucceeded, Page);
	if (!bSucceeded)
	{
		NotifyClientPrompt(TEXT("Codex.QueryFailed"),
			NSLOCTEXT("RobotPrompt", "CodexPlayerQueryFailed", "图鉴玩家列表查询失败，请稍后重试。"));
	}
}

void ARobotPlayerController::Client_CodexEntryPageResult_Implementation(const FCodexEntryPage& Page)
{
	OnCodexEntryPageResult.Broadcast(Page);
	if (!Page.bSucceeded)
	{
		NotifyClientPrompt(TEXT("Codex.QueryFailed"),
			NSLOCTEXT("RobotPrompt", "CodexEntryQueryFailed", "玩家图鉴条目查询失败：目标不存在或请求已失效。"));
	}
}

void ARobotPlayerController::Client_MiningOperationResult_Implementation(const bool bSucceeded,
	const FName MineralType, const int64 ItemCount)
{
	OnMiningOperationResult.Broadcast(bSucceeded, MineralType, ItemCount);
	if (!bSucceeded)
	{
		NotifyClientPrompt(TEXT("Mining.OperationFailed"),
			NSLOCTEXT("RobotPrompt", "MiningOperationFailed", "矿机操作失败：产物、耐久、背包或矿机状态已变化。"));
	}
}

void ARobotPlayerController::Client_PlantingOperationResult_Implementation(const EPlantingOperationResult Result,const FString& ItemId,const int64 ItemCount)
{
	OnPlantingOperationResult.Broadcast(Result,ItemId,ItemCount);
	if(Result!=EPlantingOperationResult::Accepted&&Result!=EPlantingOperationResult::Mature)
	{
		const FText Message=Result==EPlantingOperationResult::AlreadyMature?NSLOCTEXT("RobotPrompt","PlantAlreadyMature","作物已经成熟，请直接收获。"):(Result==EPlantingOperationResult::NotReady?NSLOCTEXT("RobotPrompt","PlantNotReady","作物尚未成熟。"):NSLOCTEXT("RobotPrompt","PlantOperationFailed","种植操作失败：状态、种子、距离或背包已变化。"));
		NotifyClientPrompt(TEXT("Planting.OperationFailed"),Message,ERobotPromptSeverity::Warning);
	}
}

void ARobotPlayerController::Client_RadarMapVisibilityChanged_Implementation(const bool bOpen)
{
	bRadarMapOpenRequested = bOpen;
	OnRadarMapVisibilityChanged.Broadcast(bOpen);
}


void ARobotPlayerController::Server_Teleport(FVector Location, FRotator Rotation)
{
	if (HasAuthority())
	{
		if (const auto RobotPawn = GetPawn())
		{
			RobotPawn->SetActorLocation(Location);
			RobotPawn->SetActorRotation(Rotation);
		}
	}
}

void ARobotPlayerController::Req_UnloadLevel_Implementation(const FName& MapId)
{
	if (!CanPerformGameplayActions() || MapId.IsNone() || CurrentMapId != MapId
		|| PendingMapOperationId != 0)
	{
		NotifyClientPrompt(TEXT("Map.UnloadRejected"),
			NSLOCTEXT("RobotPrompt", "MapUnloadRejected", "无法离开当前区域：角色状态或地图状态已发生变化。"));
		return;
	}

	PendingMapOperationId = NextMapOperationId++;
	if (NextMapOperationId <= 0)
	{
		NextMapOperationId = 1;
	}
	PendingMapId = MapId;
	PendingMapOperation = ERobotMapStreamingOperation::Unload;
	Server_LockHero();
	Client_UnloadLevelInstance(MapId, PendingMapOperationId);
}

void ARobotPlayerController::Client_UnloadLevelInstance_Implementation(const FName& MapId, const int32 OperationId)
{
	UMapManagerSubsystem* MapManagerSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMapManagerSubsystem>() : nullptr;
	if (MapManagerSubsystem && MapManagerSubsystem->UnLoadMap(MapId))
	{
		auto Task = MapManagerSubsystem->ShowLoadingScreen(MapId);
		const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
		const TWeakObjectPtr<UMapManagerSubsystem> WeakMapManager(MapManagerSubsystem);
		MapManagerSubsystem->CheckLevelUnload(MapId,
			[WeakThis, WeakMapManager, Task, OperationId, MapId](const bool bSuccess)
		{
			UMapManagerSubsystem* Manager = WeakMapManager.Get();
			if (!bSuccess && OperationId > 0 && Manager
				&& Manager->RestoreMapAfterFailedUnload(MapId))
			{
				Manager->CheckLevelLoad(MapId,
					[WeakThis, WeakMapManager, Task, OperationId, MapId](const bool bRestored)
				{
					if (UMapManagerSubsystem* RestoreManager = WeakMapManager.Get())
					{
						RestoreManager->HideLoadingScreen(Task);
					}
					if (ARobotPlayerController* Controller = WeakThis.Get())
					{
						if (!bRestored)
						{
							Controller->NotifyClientPrompt(TEXT("Map.UnloadRollbackFailed"),
								NSLOCTEXT("RobotPrompt", "MapUnloadRollbackFailed",
									"区域卸载失败，且本地场景恢复未完成；请重新连接当前世界。"));
						}
						Controller->Server_AcknowledgeMapStreaming(OperationId, MapId,
							ERobotMapStreamingOperation::Unload, false);
					}
				});
				return;
			}
			if (Manager)
			{
				Manager->HideLoadingScreen(Task);
			}
			if (!bSuccess && OperationId > 0)
			{
				if (ARobotPlayerController* Controller = WeakThis.Get())
				{
					Controller->NotifyClientPrompt(TEXT("Map.UnloadRollbackFailed"),
						NSLOCTEXT("RobotPrompt", "MapUnloadRollbackUnavailable",
							"区域卸载失败，且本地场景无法恢复；请重新连接当前世界。"));
				}
			}
			if (OperationId > 0)
			{
				if (ARobotPlayerController* Controller = WeakThis.Get())
				{
					Controller->Server_AcknowledgeMapStreaming(OperationId, MapId,
						ERobotMapStreamingOperation::Unload, bSuccess);
				}
			}
		});
	}
	else if (OperationId > 0)
	{
		if (MapManagerSubsystem && MapManagerSubsystem->RestoreMapAfterFailedUnload(MapId))
		{
			const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
			MapManagerSubsystem->CheckLevelLoad(MapId,
				[WeakThis, OperationId, MapId](const bool bRestored)
			{
				if (ARobotPlayerController* Controller = WeakThis.Get())
				{
					if (!bRestored)
					{
						Controller->NotifyClientPrompt(TEXT("Map.UnloadRollbackFailed"),
							NSLOCTEXT("RobotPrompt", "MapUnloadStartRollbackFailed",
								"区域卸载未能启动，且本地场景恢复未完成；请重新连接当前世界。"));
					}
					Controller->Server_AcknowledgeMapStreaming(OperationId, MapId,
						ERobotMapStreamingOperation::Unload, false);
				}
			});
		}
		else
		{
			NotifyClientPrompt(TEXT("Map.UnloadRollbackFailed"),
				NSLOCTEXT("RobotPrompt", "MapUnloadStartRollbackUnavailable",
					"区域卸载未能启动，且本地场景无法恢复；请重新连接当前世界。"));
			Server_AcknowledgeMapStreaming(OperationId, MapId, ERobotMapStreamingOperation::Unload, false);
		}
	}
}

bool ARobotPlayerController::Server_EnterWorldDungeon(const FName MapId)
{
	if (!HasAuthority() || MapId.IsNone() || PendingMapOperationId != 0
		|| (!CurrentMapId.IsNone() && CurrentMapId != MapId))
	{
		return false;
	}
	CurrentMapId = MapId;
	return true;
}

void ARobotPlayerController::Server_LeaveWorldDungeon(const FName MapId)
{
	if (HasAuthority() && !MapId.IsNone() && PendingMapOperationId == 0 && CurrentMapId == MapId)
	{
		CurrentMapId = NAME_None;
	}
}
void ARobotPlayerController::Req_LoadLevel_Implementation(const FName& MapId)
{
	if (!CanPerformGameplayActions() || MapId.IsNone() || !CurrentMapId.IsNone()
		|| PendingMapOperationId != 0 || !IsValid(GetPawn()))
	{
		NotifyClientPrompt(TEXT("Map.LoadRejected"),
			NSLOCTEXT("RobotPrompt", "MapLoadRejected", "无法进入目标区域：角色状态或地图状态不允许加载。"));
		return;
	}
	UMapManagerSubsystem* MapManagerSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMapManagerSubsystem>() : nullptr;
	FVector Location;
	FRotator Rotation;
	if (!MapManagerSubsystem || !MapManagerSubsystem->GetMapStartPoint(MapId, Location, Rotation)
		|| !MapManagerSubsystem->LoadMap(MapId))
	{
		NotifyClientPrompt(TEXT("Map.LoadStartFailed"),
			NSLOCTEXT("RobotPrompt", "MapLoadStartFailed", "目标区域加载失败，请稍后重试。"));
		return;
	}

	PendingMapOperationId = NextMapOperationId++;
	if (NextMapOperationId <= 0)
	{
		NextMapOperationId = 1;
	}
	PendingMapId = MapId;
	PendingMapOperation = ERobotMapStreamingOperation::Load;
	bPendingServerMapReady = false;
	bPendingClientMapReady = false;
	PendingMapLocation = Location;
	PendingMapRotation = Rotation;
	LastTransform = GetPawn()->GetActorTransform();
	const int32 OperationId = PendingMapOperationId;
	Server_LockHero();
	Client_LoadLevelInstance(MapId, OperationId);

	const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
	MapManagerSubsystem->CheckLevelLoad(MapId, [WeakThis, MapId, OperationId](const bool bSuccess)
	{
		ARobotPlayerController* Controller = WeakThis.Get();
		if (!Controller || Controller->PendingMapOperationId != OperationId
			|| Controller->PendingMapId != MapId
			|| Controller->PendingMapOperation != ERobotMapStreamingOperation::Load)
		{
			return;
		}
		if (!bSuccess)
		{
			Controller->AbortPendingMapStreaming(TEXT("Map.ServerLoadFailed"),
				NSLOCTEXT("RobotPrompt", "MapServerLoadFailed", "服务器未能完成区域加载，本次进入已取消。"));
			return;
		}
		Controller->bPendingServerMapReady = true;
		Controller->TryCompletePendingMapLoad();
	});
}

void ARobotPlayerController::Client_LoadLevelInstance_Implementation(const FName& MapId, const int32 OperationId)
{
	UMapManagerSubsystem* MapManagerSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMapManagerSubsystem>() : nullptr;
	if (MapManagerSubsystem && MapManagerSubsystem->LoadMap(MapId))
	{
		auto Task = MapManagerSubsystem->ShowLoadingScreen(MapId);
		const TWeakObjectPtr<ARobotPlayerController> WeakThis(this);
		const TWeakObjectPtr<UMapManagerSubsystem> WeakMapManager(MapManagerSubsystem);
		MapManagerSubsystem->CheckLevelLoad(MapId,
			[WeakThis, WeakMapManager, Task, OperationId, MapId](const bool bSuccess)
		{
			if (UMapManagerSubsystem* Manager = WeakMapManager.Get())
			{
				Manager->HideLoadingScreen(Task);
			}
			if (ARobotPlayerController* Controller = WeakThis.Get())
			{
				Controller->Server_AcknowledgeMapStreaming(OperationId, MapId,
					ERobotMapStreamingOperation::Load, bSuccess);
			}
		});
	}
	else
	{
		Server_AcknowledgeMapStreaming(OperationId, MapId, ERobotMapStreamingOperation::Load, false);
	}
}

void ARobotPlayerController::Server_AcknowledgeMapStreaming_Implementation(const int32 OperationId,
	const FName MapId, const ERobotMapStreamingOperation Operation, const bool bSucceeded)
{
	if (OperationId <= 0 || OperationId != PendingMapOperationId || MapId != PendingMapId
		|| Operation != PendingMapOperation || !bHeroLockedForStreaming)
	{
		return;
	}

	if (!bSucceeded)
	{
		AbortPendingMapStreaming(
			Operation == ERobotMapStreamingOperation::Load
				? FName(TEXT("Map.ClientLoadFailed")) : FName(TEXT("Map.ClientUnloadFailed")),
			Operation == ERobotMapStreamingOperation::Load
				? NSLOCTEXT("RobotPrompt", "MapClientLoadFailed", "本地未能完成区域加载，请检查资源后重试。")
				: NSLOCTEXT("RobotPrompt", "MapClientUnloadFailed", "本地未能完成区域卸载，你仍停留在当前区域。"));
		return;
	}

	if (Operation == ERobotMapStreamingOperation::Load)
	{
		bPendingClientMapReady = true;
		TryCompletePendingMapLoad();
		return;
	}

	const FName CompletedMapId = PendingMapId;
	CurrentMapId = NAME_None;
	Server_Teleport(LastTransform.GetLocation(), LastTransform.Rotator());
	if (UMapManagerSubsystem* MapManagerSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMapManagerSubsystem>() : nullptr)
	{
		MapManagerSubsystem->Server_TryUnloadMap(CompletedMapId);
	}
	ResetPendingMapStreaming();
	Server_UnlockHero();
	NotifyClientPrompt(TEXT("Map.UnloadSucceeded"),
		NSLOCTEXT("RobotPrompt", "MapUnloadSucceeded", "已离开当前区域。"), ERobotPromptSeverity::Success);
}

void ARobotPlayerController::TryCompletePendingMapLoad()
{
	if (!HasAuthority() || PendingMapOperationId == 0
		|| PendingMapOperation != ERobotMapStreamingOperation::Load
		|| !bPendingServerMapReady || !bPendingClientMapReady)
	{
		return;
	}

	const FName CompletedMapId = PendingMapId;
	CurrentMapId = CompletedMapId;
	Server_Teleport(PendingMapLocation, PendingMapRotation);
	ResetPendingMapStreaming();
	Server_UnlockHero();
	NotifyClientPrompt(TEXT("Map.LoadSucceeded"),
		NSLOCTEXT("RobotPrompt", "MapLoadSucceeded", "目标区域加载完成。"), ERobotPromptSeverity::Success);
}

void ARobotPlayerController::AbortPendingMapStreaming(const FName ErrorCode, const FText& ErrorMessage)
{
	if (!HasAuthority() || PendingMapOperationId == 0)
	{
		return;
	}

	const FName FailedMapId = PendingMapId;
	const ERobotMapStreamingOperation FailedOperation = PendingMapOperation;
	if (FailedOperation == ERobotMapStreamingOperation::Load)
	{
		Client_UnloadLevelInstance(FailedMapId, INDEX_NONE);
		if (UMapManagerSubsystem* MapManagerSubsystem = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UMapManagerSubsystem>() : nullptr)
		{
			MapManagerSubsystem->Server_TryUnloadMap(FailedMapId);
		}
	}

	ResetPendingMapStreaming();
	Server_UnlockHero();
	NotifyClientPrompt(ErrorCode, ErrorMessage);
}

void ARobotPlayerController::ResetPendingMapStreaming()
{
	PendingMapOperationId = 0;
	PendingMapId = NAME_None;
	PendingMapOperation = ERobotMapStreamingOperation::Load;
	bPendingServerMapReady = false;
	bPendingClientMapReady = false;
	PendingMapLocation = FVector::ZeroVector;
	PendingMapRotation = FRotator::ZeroRotator;
}

