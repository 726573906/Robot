// Fill out your copyright notice in the Description page of Project Settings.

#include "MechanicalCoreSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

#include "Data/MechanicalCoreConfigDataAsset.h"
#include "Data/MechanicalCoreItem.h"
#include "Data/MechanicalCoreSaveGame.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeSystemTags.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeTags.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"
#include "Robot/Core/Character/RobotCharacter.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/TalentTree/TalentTreeComponent.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/Pet/PetSubsystem.h"
#include "Robot/Modules/Pet/PetSummonAbility.h"
#include "GameFramework/GameStateBase.h"
#include "TimerManager.h"

namespace
{
	const FName MechanicalCoreSaveParticipant(TEXT("MechanicalCore"));
	/** 等待机械核心写盘/事务收敛的最长时间，超时后必须给出确定失败回执。 */
	constexpr double PendingEquipmentResolveTimeoutSeconds = 30.0;

	bool SortCoreBySlot(const FMechanicalCoreData& Left, const FMechanicalCoreData& Right)
	{
		return Left.SlotIndex < Right.SlotIndex;
	}
}

TMap<FGameplayTag, float> UMechanicalCoreSubsystem::GetConfiguredAttributes(const FMechanicalCoreConfig& Config)
{
	TMap<FGameplayTag, float> Attributes;
	for (const TPair<FGameplayTag, float>& Pair : Config.Attributes)
	{
		if (Pair.Key.IsValid() && FMath::IsFinite(Pair.Value))
		{
			Attributes.Add(Pair.Key, FMath::Max(0.0f, Pair.Value));
		}
	}
	return Attributes;
}

bool UMechanicalCoreSubsystem::NormalizeCoreXAttribute(FMechanicalCoreData& Core,
	const FMechanicalCoreConfig& Config, const TMap<FGameplayTag, float>* ItemAttributes)
{
	const TMap<FGameplayTag, float> Maximums = GetConfiguredAttributes(Config);
	TMap<FGameplayTag, float> Normalized;
	const bool bPristineInventoryItem = ItemAttributes && ItemAttributes->IsEmpty();
	for (const TPair<FGameplayTag, float>& Pair : Maximums)
	{
		const float Maximum = Pair.Value;
		const float* SavedValue = ItemAttributes
			? ItemAttributes->Find(Pair.Key) : Core.XAttribute.Find(Pair.Key);
		const float CurrentValue = SavedValue ? *SavedValue : (bPristineInventoryItem ? Maximum : 0.0f);
		Normalized.Add(Pair.Key, Maximum > 0.0f
			? FMath::Clamp(FMath::IsFinite(CurrentValue) ? CurrentValue : Maximum, 0.0f, Maximum)
			: Maximum);
	}
	const bool bChanged = Core.XAttribute.OrderIndependentCompareEqual(Normalized) == false;
	Core.XAttribute = MoveTemp(Normalized);
	return bChanged;
}

void UMechanicalCoreSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
	if (UDataAssetSubsystem* DataAssets = GetGameInstance()->GetSubsystem<UDataAssetSubsystem>())
	{
		DataAssets->DataAssetLoaded.AddDynamic(this, &UMechanicalCoreSubsystem::OnDataAssetsLoaded);
	}
}

void UMechanicalCoreSubsystem::Deinitialize()
{
	if (UDataAssetSubsystem* DataAssets = GetGameInstance()->GetSubsystem<UDataAssetSubsystem>())
	{
		DataAssets->DataAssetLoaded.RemoveAll(this);
	}
	RuntimeCoresByUser.Reset();
	ActiveTransactions.Reset();
	ActiveCoreDamageSaves.Reset();
	Super::Deinitialize();
}

FString UMechanicalCoreSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Game_MechanicalCore);
}

TSubclassOf<UBaseSaveGame> UMechanicalCoreSubsystem::GetSaveGameClass()
{
	return UMechanicalCoreSaveGame::StaticClass();
}

ARobotPlayerState* UMechanicalCoreSubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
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

UMechanicalCoreConfigDataAsset* UMechanicalCoreSubsystem::GetMechanicalCoreConfigDataAsset() const
{
	UDataAssetSubsystem* DataAssets = GetGameInstance() ? GetGameInstance()->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	UMechanicalCoreConfigDataAsset* ConfigAsset = nullptr;
	if (DataAssets)
	{
		DataAssets->GetConfigDataAsset<UMechanicalCoreConfigDataAsset>(
			UMechanicalCoreConfigDataAsset::GetMechanicalCoreConfigDataAssetName(), ConfigAsset);
	}
	return ConfigAsset;
}

bool UMechanicalCoreSubsystem::ValidateCoreConfiguration(FString& OutError) const
{
	const UMechanicalCoreConfigDataAsset* Configuration = GetMechanicalCoreConfigDataAsset();
	if (!Configuration)
	{
		OutError = TEXT("缺少主资产 RobotMechanicalCoreConfigDataAsset。");
		return false;
	}
	return Configuration->ValidateConfiguration(OutError);
}

bool UMechanicalCoreSubsystem::ResolveCoreConfig(const FString& ItemId, FMechanicalCoreConfig& OutConfig) const
{
	UMechanicalCoreConfigDataAsset* ConfigAsset = GetMechanicalCoreConfigDataAsset();
	UInventorySubsystem* Inventory = GetGameInstance() ? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	FItemConfig ItemConfig;
	if (!ConfigAsset || !Inventory || !Inventory->GetItemConfigDataAsset()
		|| !Inventory->GetItemConfigDataAsset()->GetItemConfigByItemId(ItemId, ItemConfig)
		|| !ConfigAsset->GetCoreConfig(ItemId, OutConfig))
	{
		return false;
	}
	const TMap<FGameplayTag, float> Attributes = GetConfiguredAttributes(OutConfig);
	for (const TPair<FGameplayTag, float>& Pair : Attributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f) return false;
	}
	if (OutConfig.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Attack && OutConfig.DamageTypes.IsEmpty())
	{
		return false;
	}
	if (!OutConfig.SkillId.IsEmpty())
	{
		if (!ConfigAsset->ResolveSkillAbility(OutConfig.SkillId))
		{
			UE_LOG(LogTemp, Error, TEXT("机械核心技能未映射到 Ability。ItemId=%s SkillId=%s"),
				*ItemId, *OutConfig.SkillId);
			return false;
		}
	}
	if (!OutConfig.PetId.IsEmpty())
	{
		const UPetSubsystem* Pets = GetGameInstance()->GetSubsystem<UPetSubsystem>();
		if (!Pets || !Pets->IsPetConfigured(OutConfig.PetId))
		{
			UE_LOG(LogTemp, Error, TEXT("机械核心引用的宠物配置无效。ItemId=%s PetId=%s"),
				*ItemId, *OutConfig.PetId);
			return false;
		}
	}
	return true;
}

FString UMechanicalCoreSubsystem::MakeCoreRuntimeKey(const int32 SlotIndex) const
{
	return FString::Printf(TEXT("Slot%d"), SlotIndex);
}

bool UMechanicalCoreSubsystem::Server_EquipCore(const FUniqueNetIdRepl& UserId, const FString& CoreItemId,
	const int32 PreferredSlot, const FRobotWriteSaveCallback& Callback)
{
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	ARobotCharacter* Character = PlayerState ? PlayerState->GetRobotCharacter() : nullptr;
	URobotAbilitySystemComponent* ASC = PlayerState ? PlayerState->GetRobotAbilitySystemComponent() : nullptr;
	UInventoryComponent* InventoryComponent = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	FMechanicalCoreConfig Config;
	if (!UserId.IsValid() || CoreItemId.IsEmpty() || !PlayerState || !PlayerState->HasAuthority()
		|| !Character || !ASC || !InventoryComponent || !Inventory || !SaveGame || !Server
		|| !Server->IsPlayerReady(UserId)
		|| (ASC->DeathState != ERobotDeathState::Alive && ASC->DeathState != ERobotDeathState::Immortal)
		|| ActiveCoreDamageSaves.Contains(RobotPlayerIdentity::MakeKey(UserId))
		|| !SaveGame->PendingTransactions.IsEmpty() || SaveGame->PendingDeathDropId != INDEX_NONE
		|| !ResolveCoreConfig(CoreItemId, Config)
		|| InventoryComponent->Server_GetItemCount(CoreItemId) <= 0)
	{
		return false;
	}
	const URobotTalentTreeComponent* TalentTree = PlayerState->GetTalentTreeComponent();
	const int32 SlotCount = TalentTree
		? FMath::Min(Character->GetMechanicalCoreSlotCount(), TalentTree->GetMechanicalCoreSlotCount()) : 0;
	int32 SlotIndex = PreferredSlot;
	if (SlotIndex == INDEX_NONE)
	{
		for (int32 Candidate = 0; Candidate < SlotCount; ++Candidate)
		{
			if (!SaveGame->EquippedCores.ContainsByPredicate([Candidate](const FMechanicalCoreData& Core)
			{
				return Core.SlotIndex == Candidate;
			}))
			{
				SlotIndex = Candidate;
				break;
			}
		}
	}
	if (SlotIndex < 0 || SlotIndex >= SlotCount || SaveGame->EquippedCores.ContainsByPredicate(
		[SlotIndex](const FMechanicalCoreData& Core) { return Core.SlotIndex == SlotIndex; }))
	{
		return false;
	}

	TArray<FItemData> InventoryItems;
	InventoryComponent->Server_GetItems(InventoryItems);
	const FItemData* SourceItem = InventoryItems.FindByPredicate([&CoreItemId](const FItemData& Item)
	{
		return Item.ItemId.Equals(CoreItemId, ESearchCase::CaseSensitive)
			&& Item.Count > 0 && Item.Value == 0;
	});
	if (!SourceItem)
	{
		return false;
	}
	FMechanicalCoreTransactionJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.Operation = EMechanicalCoreTransactionOperation::Equip;
	Journal.CoreData.MechanicalCoreCfgId = CoreItemId;
	Journal.CoreData.SlotIndex = SlotIndex;
	Journal.InventoryAttributeValues = SourceItem->AttributeValues;
	Journal.InventoryItemId = CoreItemId;
	Journal.InventoryItemDelta = -1;
	Journal.InventorySlot = SourceItem->Slot;
	NormalizeCoreXAttribute(Journal.CoreData, Config, &SourceItem->AttributeValues);
	SaveGame->PendingTransactions.Add(Journal.TransactionId, Journal);
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId = Journal.TransactionId, Callback](const bool bSaved)
	{
		if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get())
		{
			if (bSaved)
			{
				Subsystem->ProcessTransaction(UserId, TransactionId, Callback);
			}
			else if (UMechanicalCoreSaveGame* CurrentSave = Subsystem->GetSaveGame<UMechanicalCoreSaveGame>(UserId))
			{
				CurrentSave->PendingTransactions.Remove(TransactionId);
				if (Callback) Callback(false);
			}
			else if (Callback) Callback(false);
		}
		else if (Callback) Callback(false);
	});
	return true;
}

float UMechanicalCoreSubsystem::GetEquippedCoreWeight(const FUniqueNetIdRepl& UserId)
{
	const UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	if (!SaveGame) return 0.0f;
	double Total = 0.0;
	for (const FMechanicalCoreData& Core : SaveGame->EquippedCores)
	{
		FMechanicalCoreConfig Config;
		if (ResolveCoreConfig(Core.MechanicalCoreCfgId, Config) && FMath::IsFinite(Config.Weight))
		{
			Total += FMath::Max(0.0f, Config.Weight);
		}
	}
	return static_cast<float>(FMath::Min(Total, static_cast<double>(MAX_flt)));
}

bool UMechanicalCoreSubsystem::HasPendingEquipmentTransactions(const FUniqueNetIdRepl& UserId)
{
	const UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	return SaveGame && (ActiveCoreDamageSaves.Contains(RobotPlayerIdentity::MakeKey(UserId))
		|| !SaveGame->PendingTransactions.IsEmpty());
}

void UMechanicalCoreSubsystem::ResolvePendingEquipmentTransactions(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback, const double DeadlineSeconds)
{
	const double EffectiveDeadline = DeadlineSeconds > 0.0
		? DeadlineSeconds : FPlatformTime::Seconds() + PendingEquipmentResolveTimeoutSeconds;
	const auto RetryOrFail = [this, UserId, Callback, EffectiveDeadline]()
	{
		if (FPlatformTime::Seconds() >= EffectiveDeadline)
		{
			UE_LOG(LogTemp, Error, TEXT("机械核心装备事务等待超时，停止逐帧重试。UserId=%s"), *UserId.ToString());
			if (Callback) Callback(false);
			return;
		}
		UWorld* World = GetWorld();
		if (!World)
		{
			if (Callback) Callback(false);
			return;
		}
		const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
		World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda(
			[WeakThis, UserId, Callback, EffectiveDeadline]()
			{
				if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get())
				{
					Subsystem->ResolvePendingEquipmentTransactions(UserId, Callback, EffectiveDeadline);
				}
				else if (Callback)
				{
					Callback(false);
				}
			}));
	};
	if (ActiveCoreDamageSaves.Contains(RobotPlayerIdentity::MakeKey(UserId)))
	{
		RetryOrFail();
		return;
	}
	const FString ActivePrefix = RobotPlayerIdentity::MakeKey(UserId) + TEXT("|");
	for (const FString& ActiveTransaction : ActiveTransactions)
	{
		if (ActiveTransaction.StartsWith(ActivePrefix))
		{
			RetryOrFail();
			return;
		}
	}
	RecoverNextTransaction(UserId, Callback);
}

bool UMechanicalCoreSubsystem::Server_UnequipCore(const FUniqueNetIdRepl& UserId, const int32 SlotIndex,
	const FRobotWriteSaveCallback& Callback)
{
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	URobotAbilitySystemComponent* ASC = PlayerState ? PlayerState->GetRobotAbilitySystemComponent() : nullptr;
	UInventoryComponent* InventoryComponent = PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FMechanicalCoreData* Core = SaveGame ? SaveGame->EquippedCores.FindByPredicate(
		[SlotIndex](const FMechanicalCoreData& Item) { return Item.SlotIndex == SlotIndex; }) : nullptr;
	FMechanicalCoreConfig Config;
	if (!UserId.IsValid() || SlotIndex < 0 || !PlayerState || !PlayerState->HasAuthority() || !ASC
		|| !InventoryComponent || !Inventory
		|| (ASC->DeathState != ERobotDeathState::Alive && ASC->DeathState != ERobotDeathState::Immortal)
		|| !SaveGame || !Core
		|| ActiveCoreDamageSaves.Contains(RobotPlayerIdentity::MakeKey(UserId))
		|| !SaveGame->PendingTransactions.IsEmpty() || SaveGame->PendingDeathDropId != INDEX_NONE
		|| !Server || !Server->IsPlayerReady(UserId)
		|| !ResolveCoreConfig(Core->MechanicalCoreCfgId, Config))
	{
		return false;
	}
	TArray<FItemData> InventoryItems;
	InventoryComponent->Server_GetItems(InventoryItems);
	const int32 MaxStack = Inventory->GetItemMaxStack(Core->MechanicalCoreCfgId);
	int32 TargetInventorySlot = INDEX_NONE;
	TSet<int32> OccupiedSlots;
	for (const FItemData& Item : InventoryItems)
	{
		OccupiedSlots.Add(Item.Slot);
		if (TargetInventorySlot == INDEX_NONE
			&& Item.ItemId.Equals(Core->MechanicalCoreCfgId, ESearchCase::CaseSensitive)
			&& Item.Value == 0
			&& Item.AttributeValues.OrderIndependentCompareEqual(Core->XAttribute)
			&& Item.Count > 0
			&& (MaxStack <= 0 || Item.Count < MaxStack))
		{
			TargetInventorySlot = Item.Slot;
		}
	}
	if (TargetInventorySlot == INDEX_NONE)
	{
		for (int32 Candidate = 0; Candidate < InventoryComponent->Server_GetInventorySize(); ++Candidate)
		{
			if (!OccupiedSlots.Contains(Candidate))
			{
				TargetInventorySlot = Candidate;
				break;
			}
		}
	}
	int64 ValidatedCount = 0;
	int32 ValidatedSlot = INDEX_NONE;
	FItemData UnequippedItem;
	UnequippedItem.Slot = TargetInventorySlot;
	UnequippedItem.ItemId = Core->MechanicalCoreCfgId;
	UnequippedItem.Count = 1;
	UnequippedItem.Value = 0;
	UnequippedItem.AttributeValues = Core->XAttribute;
	if (TargetInventorySlot < 0
		|| !InventoryComponent->Server_CheckSlotForItem(UnequippedItem, 1,
			ValidatedCount, ValidatedSlot, TargetInventorySlot)
		|| ValidatedCount != 1 || ValidatedSlot != TargetInventorySlot)
	{
		return false;
	}
	FMechanicalCoreTransactionJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.Operation = EMechanicalCoreTransactionOperation::Unequip;
	Journal.CoreData = *Core;
	Journal.InventoryAttributeValues = Core->XAttribute;
	Journal.InventoryItemId = Core->MechanicalCoreCfgId;
	Journal.InventoryItemDelta = 1;
	Journal.InventorySlot = TargetInventorySlot;
	SaveGame->PendingTransactions.Add(Journal.TransactionId, Journal);
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, TransactionId = Journal.TransactionId, Callback](const bool bSaved)
	{
		if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get())
		{
			if (bSaved)
			{
				Subsystem->ProcessTransaction(UserId, TransactionId, Callback);
			}
			else if (UMechanicalCoreSaveGame* CurrentSave = Subsystem->GetSaveGame<UMechanicalCoreSaveGame>(UserId))
			{
				CurrentSave->PendingTransactions.Remove(TransactionId);
				if (Callback) Callback(false);
			}
			else if (Callback) Callback(false);
		}
		else if (Callback) Callback(false);
	});
	return true;
}

bool UMechanicalCoreSubsystem::ApplyJournalToCoreSave(UMechanicalCoreSaveGame* SaveGame,
	const FMechanicalCoreTransactionJournal& Journal) const
{
	if (!SaveGame)
	{
		return false;
	}
	const int32 ExistingIndex = SaveGame->EquippedCores.IndexOfByPredicate([&Journal](const FMechanicalCoreData& Core)
	{
		return Core.SlotIndex == Journal.CoreData.SlotIndex;
	});
	if (Journal.Operation == EMechanicalCoreTransactionOperation::Equip)
	{
		if (ExistingIndex != INDEX_NONE)
		{
			return SaveGame->EquippedCores[ExistingIndex].MechanicalCoreCfgId == Journal.CoreData.MechanicalCoreCfgId;
		}
		SaveGame->EquippedCores.Add(Journal.CoreData);
		SaveGame->EquippedCores.Sort(SortCoreBySlot);
		return true;
	}
	if (Journal.Operation == EMechanicalCoreTransactionOperation::Repair)
	{
		if (ExistingIndex == INDEX_NONE
			|| SaveGame->EquippedCores[ExistingIndex].MechanicalCoreCfgId
				!= Journal.CoreData.MechanicalCoreCfgId)
		{
			return false;
		}
		SaveGame->EquippedCores[ExistingIndex] = Journal.CoreData;
		return true;
	}
	if (ExistingIndex == INDEX_NONE)
	{
		return true;
	}
	if (SaveGame->EquippedCores[ExistingIndex].MechanicalCoreCfgId != Journal.CoreData.MechanicalCoreCfgId)
	{
		return false;
	}
	SaveGame->EquippedCores.RemoveAt(ExistingIndex);
	return true;
}

void UMechanicalCoreSubsystem::ProcessTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const FRobotWriteSaveCallback& Callback)
{
	const FString ActiveKey = RobotPlayerIdentity::MakeKey(UserId) + TEXT("|") + TransactionId;
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	const FMechanicalCoreTransactionJournal* JournalPtr = SaveGame ? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!JournalPtr || !Inventory || ActiveTransactions.Contains(ActiveKey))
	{
		if (Callback) Callback(false);
		return;
	}
	if (JournalPtr->Phase == EMechanicalCoreTransactionPhase::InventoryCommitted)
	{
		CompleteCommittedTransaction(UserId, TransactionId, Callback);
		return;
	}
	ActiveTransactions.Add(ActiveKey);
	const FMechanicalCoreTransactionJournal Journal = *JournalPtr;
	FItemData Change;
	Change.Slot = INDEX_NONE;
	Change.ItemId = Journal.InventoryItemId;
	Change.Count = Journal.InventoryItemDelta;
	Change.Value = 0;
	Change.AttributeValues = Journal.InventoryAttributeValues;
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	TArray<FItemData> Changes;
	Changes.Add(Change);
	FRobotWriteSaveCallback InventoryCompletion =
		[WeakThis, UserId, TransactionId, ActiveKey, Journal, Callback](const bool bInventorySaved)
	{
		UMechanicalCoreSubsystem* Subsystem = WeakThis.Get();
		UMechanicalCoreSaveGame* CurrentSave = Subsystem ? Subsystem->GetSaveGame<UMechanicalCoreSaveGame>(UserId) : nullptr;
		if (!Subsystem || !CurrentSave)
		{
			if (Callback) Callback(false);
			return;
		}
		if (!bInventorySaved)
		{
			CurrentSave->PendingTransactions.Remove(TransactionId);
			Subsystem->Server_SaveSaveGame(UserId, CurrentSave,
				[WeakThis, ActiveKey, Callback](const bool)
				{
					if (UMechanicalCoreSubsystem* Inner = WeakThis.Get()) Inner->ActiveTransactions.Remove(ActiveKey);
					if (Callback) Callback(false);
				});
			return;
		}
		const TArray<FMechanicalCoreData> OriginalCores = CurrentSave->EquippedCores;
		if (!Subsystem->ApplyJournalToCoreSave(CurrentSave, Journal))
		{
			Subsystem->ActiveTransactions.Remove(ActiveKey);
			if (Callback) Callback(false);
			return;
		}
		FMechanicalCoreTransactionJournal* CurrentJournal = CurrentSave->PendingTransactions.Find(TransactionId);
		if (!CurrentJournal)
		{
			Subsystem->ActiveTransactions.Remove(ActiveKey);
			if (Callback) Callback(false);
			return;
		}
		CurrentJournal->Phase = EMechanicalCoreTransactionPhase::InventoryCommitted;
		Subsystem->Server_SaveSaveGame(UserId, CurrentSave,
			[WeakThis, UserId, TransactionId, ActiveKey, OriginalCores, Callback](const bool bCoreSaved)
			{
				UMechanicalCoreSubsystem* Inner = WeakThis.Get();
				if (!Inner)
				{
					if (Callback) Callback(false);
					return;
				}
				Inner->ActiveTransactions.Remove(ActiveKey);
				if (!bCoreSaved)
				{
					if (UMechanicalCoreSaveGame* FailedSave = Inner->GetSaveGame<UMechanicalCoreSaveGame>(UserId))
					{
						FailedSave->EquippedCores = OriginalCores;
						if (FMechanicalCoreTransactionJournal* FailedJournal = FailedSave->PendingTransactions.Find(TransactionId))
						{
							FailedJournal->Phase = EMechanicalCoreTransactionPhase::Prepared;
						}
					}
					if (Callback) Callback(false);
					return;
				}
				Inner->CompleteCommittedTransaction(UserId, TransactionId, Callback);
			});
	};
	if (Journal.InventorySlot >= 0)
	{
		Inventory->ApplyInventoryTransaction(UserId, TransactionId, Journal.InventorySlot,
			Change, InventoryCompletion, true);
	}
	else
	{
		Inventory->ApplyInventoryBatchTransaction(UserId, TransactionId, Changes, InventoryCompletion);
	}
}

void UMechanicalCoreSubsystem::CompleteCommittedTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const FRobotWriteSaveCallback& Callback)
{
	const FString ActiveKey = RobotPlayerIdentity::MakeKey(UserId) + TEXT("|") + TransactionId;
	if (ActiveTransactions.Contains(ActiveKey))
	{
		if (Callback) Callback(false);
		return;
	}
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	FMechanicalCoreTransactionJournal* Journal = SaveGame ? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!Journal || !Inventory || Journal->Phase != EMechanicalCoreTransactionPhase::InventoryCommitted)
	{
		if (Callback) Callback(false);
		return;
	}
	const FMechanicalCoreTransactionJournal JournalCopy = *Journal;
	ActiveTransactions.Add(ActiveKey);
	RefreshEquippedCoreRuntime(UserId);
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	Inventory->FinalizeInventoryTransaction(UserId, TransactionId,
		[WeakThis, UserId, TransactionId, ActiveKey, JournalCopy, Callback](const bool bFinalized)
	{
		UMechanicalCoreSubsystem* Subsystem = WeakThis.Get();
		UMechanicalCoreSaveGame* CurrentSave = Subsystem ? Subsystem->GetSaveGame<UMechanicalCoreSaveGame>(UserId) : nullptr;
		if (!Subsystem || !CurrentSave || !bFinalized)
		{
			if (Subsystem) Subsystem->ActiveTransactions.Remove(ActiveKey);
			if (Callback) Callback(false);
			return;
		}
		CurrentSave->PendingTransactions.Remove(TransactionId);
		Subsystem->Server_SaveSaveGame(UserId, CurrentSave,
			[WeakThis, UserId, ActiveKey, JournalCopy, Callback](const bool bSaved)
		{
			if (UMechanicalCoreSubsystem* Inner = WeakThis.Get())
			{
				Inner->ActiveTransactions.Remove(ActiveKey);
				if (!bSaved)
				{
					if (UMechanicalCoreSaveGame* FailedSave = Inner->GetSaveGame<UMechanicalCoreSaveGame>(UserId))
					{
						FailedSave->PendingTransactions.Add(JournalCopy.TransactionId, JournalCopy);
					}
				}
			}
			if (Callback) Callback(bSaved);
			});
	});
}

void UMechanicalCoreSubsystem::RecoverNextTransaction(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	if (!SaveGame || SaveGame->PendingTransactions.IsEmpty())
	{
		if (Callback) Callback(SaveGame != nullptr);
		return;
	}
	FString Next;
	for (const TPair<FString, FMechanicalCoreTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		Next = Pair.Key;
		break;
	}
	if (Next.IsEmpty())
	{
		if (Callback) Callback(false);
		return;
	}
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	ProcessTransaction(UserId, Next, [WeakThis, UserId, Callback](const bool bSucceeded)
	{
		if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get(); Subsystem && bSucceeded)
		{
			Subsystem->RecoverNextTransaction(UserId, Callback);
		}
		else if (Callback)
		{
			Callback(false);
		}
	});
}

void UMechanicalCoreSubsystem::RefreshEquippedCoreRuntime(const FUniqueNetIdRepl& UserId,
	const bool bRebuildCoreActors, const bool bResetSelectedCore)
{
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	ARobotCharacter* Character = PlayerState ? PlayerState->GetRobotCharacter() : nullptr;
	URobotAbilitySystemComponent* ASC = PlayerState ? PlayerState->GetRobotAbilitySystemComponent() : nullptr;
	if (!SaveGame || !PlayerState || !PlayerState->HasAuthority() || !Character || !ASC)
	{
		return;
	}
	FReplicatedMechanicalCoreState PreviousSelectedCore;
	const bool bRestoreSelectedCore = !bResetSelectedCore
		&& ASC->GetSelectedMechanicalCoreState(PreviousSelectedCore);
	ASC->Server_ClearMechanicalCoreAttributes();
	ASC->Server_ClearMechanicalCoreAbilities();
	ASC->Server_ClearMechanicalCoreCombatStates();
	FMechanicalCoreRuntimeCollection NewRuntime;
	TArray<FMechanicalCoreActorSpawnData> ActorData;
	TArray<FReplicatedMechanicalCoreState> ReplicatedCoreStates;
	bool bHasRadarCore = false;
	const URobotTalentTreeComponent* TalentTree = PlayerState->GetTalentTreeComponent();
	const int32 AvailableSlots = TalentTree
		? FMath::Min(Character->GetMechanicalCoreSlotCount(), TalentTree->GetMechanicalCoreSlotCount()) : 0;
	ActorData.SetNum(Character->GetMechanicalCoreSlotCount());
	TArray<FMechanicalCoreData> SortedCores = SaveGame->EquippedCores;
	SortedCores.Sort(SortCoreBySlot);
	for (const FMechanicalCoreData& CoreData : SortedCores)
	{
		FMechanicalCoreConfig Config;
		if (CoreData.SlotIndex < 0 || CoreData.SlotIndex >= AvailableSlots
			|| !ResolveCoreConfig(CoreData.MechanicalCoreCfgId, Config))
		{
			continue;
		}
		UMechanicalCoreItem* RuntimeItem = NewObject<UMechanicalCoreItem>(this);
		const FString RuntimeKey = MakeCoreRuntimeKey(CoreData.SlotIndex);
		if (!RuntimeItem->Initialize(CoreData, Config, RuntimeKey))
		{
			continue;
		}
		const TMap<FGameplayTag, float> Attributes = GetConfiguredAttributes(Config);
		const TMap<FGameplayTag, float>& CurrentContributions = RuntimeItem->GetCurrentAttribute();
		if (!ASC->Server_AddMechanicalCoreAttributeContainer(RuntimeItem))
		{
			continue;
		}
		NewRuntime.Items.Add(RuntimeItem);
		if (Config.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet)
		{
			ASC->Server_GrantMechanicalCoreAbility(RuntimeKey, URobotPetSummonAbility::StaticClass());
		}
		else if (Config.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Attack)
		{
			if (UMechanicalCoreConfigDataAsset* Asset = GetMechanicalCoreConfigDataAsset(); Asset && !Config.SkillId.IsEmpty())
			{
				if (TSubclassOf<URobotGameplayAbility> Extra = Asset->ResolveSkillAbility(Config.SkillId))
				{
					ASC->Server_GrantMechanicalCoreAbility(MakeCoreRuntimeKey(CoreData.SlotIndex), Extra);
				}
			}
		}
		FReplicatedMechanicalCoreState CombatState;
		CombatState.CoreKey = MakeCoreRuntimeKey(CoreData.SlotIndex);
		CombatState.CoreConfigId = CoreData.MechanicalCoreCfgId;
		CombatState.SlotIndex = CoreData.SlotIndex;
		if (Config.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet)
		{
			CombatState.SkillTag = URobotPetSummonAbility::StaticClass()->GetDefaultObject<URobotPetSummonAbility>()->GetTag();
		}
		else if (!Config.SkillId.IsEmpty())
		{
			if (UMechanicalCoreConfigDataAsset* Asset = GetMechanicalCoreConfigDataAsset())
			{
				if (TSubclassOf<URobotGameplayAbility> Skill = Asset->ResolveSkillAbility(Config.SkillId))
				{
					CombatState.SkillTag = Skill.GetDefaultObject()->GetTag();
				}
			}
		}
		CombatState.CurrentAttributes = CurrentContributions;
		CombatState.MaxAttributes = Attributes;
		float CurrentCoreHealth = 0.0f;
		float MaximumCoreHealth = 0.0f;
		for (const TPair<FGameplayTag, float>& Pair : Attributes)
		{
			MaximumCoreHealth += FMath::Max(0.0f, Pair.Value);
			CurrentCoreHealth += FMath::Max(0.0f, CurrentContributions.FindRef(Pair.Key));
		}
		CombatState.bIsDamaged = MaximumCoreHealth > UE_KINDA_SMALL_NUMBER
			&& CurrentCoreHealth <= UE_KINDA_SMALL_NUMBER;
		CombatState.DamageShareWeight = Config.DamageShareWeight;
		CombatState.EquipmentType = Config.EquipmentType;
		CombatState.DamageTypes = Config.DamageTypes;
		CombatState.AttackTemperatureDelta = Config.AttackTemperatureDelta;
		CombatState.SkillEnergyCost = Config.SkillEnergyCost;
		ASC->Server_SetMechanicalCoreCombatState(CombatState.CoreKey, CombatState, Config.BuffResistanceLevels);
		ASC->Server_SetMechanicalCoreProjectileConfig(CombatState.CoreKey, Config.Projectile);
		ReplicatedCoreStates.Add(CombatState);
		if (Config.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Radar && !CombatState.bIsDamaged)
		{
			bHasRadarCore = true;
		}
		FMechanicalCoreActorSpawnData& SpawnData = ActorData[CoreData.SlotIndex];
		SpawnData.ActorClass = Config.CoreActor;
		SpawnData.CoreKey = CombatState.CoreKey;
		SpawnData.CollisionChannel = Config.Projectile.CoreCollisionChannel;
		SpawnData.MaxHealth = MaximumCoreHealth;
		SpawnData.CurrentHealth = CurrentCoreHealth;
	}
	ASC->Server_RefreshTotalAttributeState();
	RuntimeCoresByUser.Add(RobotPlayerIdentity::MakeKey(UserId), MoveTemp(NewRuntime));
	Character->Server_SetMechanicalCoreStates(ReplicatedCoreStates);
	if (bRebuildCoreActors)
	{
		Character->Server_RefreshMechanicalCoreActors(ActorData);
	}
	else
	{
		Character->Server_UpdateMechanicalCoreActors(ActorData);
	}
	if (bRestoreSelectedCore && !PreviousSelectedCore.CoreKey.IsEmpty())
	{
		ASC->Server_SelectMechanicalCore(PreviousSelectedCore.CoreKey);
	}
	else if (bResetSelectedCore)
	{
		ASC->ResetSelectedMechanicalCore();
	}
	if (UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>())
	{
		Inventory->Server_RebuildCarryState();
	}
	if (UPetSubsystem* PetSubsystem = GetGameInstance()->GetSubsystem<UPetSubsystem>())
	{
		PetSubsystem->RefreshPlayerPets(UserId);
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	OnRadarMapVisibilityChanged.Broadcast(UserKey, bHasRadarCore);
	if (ARobotPlayerController* PlayerController = PlayerState->GetRobotPlayerController())
	{
		PlayerController->Client_RadarMapVisibilityChanged(bHasRadarCore);
	}
}

FString UMechanicalCoreSubsystem::GetEquippedPetId(const FUniqueNetIdRepl& UserId) const
{
	TMap<int32, FString> PetIds;
	GetEquippedPetIds(UserId, PetIds);
	int32 FirstSlot = MAX_int32;
	const FString* FirstPetId = nullptr;
	for (const TPair<int32, FString>& Pair : PetIds)
	{
		if (Pair.Key < FirstSlot)
		{
			FirstSlot = Pair.Key;
			FirstPetId = &Pair.Value;
		}
	}
	return FirstPetId ? *FirstPetId : FString();
}

bool UMechanicalCoreSubsystem::HasEquippedRadarCore(const FUniqueNetIdRepl& UserId) const
{
	const ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	const ARobotCharacter* Character = PlayerState ? PlayerState->GetRobotCharacter() : nullptr;
	if (!Character)
	{
		return false;
	}
	for (const FReplicatedMechanicalCoreState& State : Character->GetMechanicalCoreStates())
	{
		FMechanicalCoreConfig Config;
		if (State.SlotIndex >= 0 && !State.bIsDamaged
			&& ResolveCoreConfig(State.CoreConfigId, Config)
			&& Config.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Radar)
		{
			return true;
		}
	}
	return false;
}

void UMechanicalCoreSubsystem::GetEquippedPetIds(const FUniqueNetIdRepl& UserId,
	TMap<int32, FString>& OutPetIds) const
{
	OutPetIds.Reset();
	const ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	const ARobotCharacter* Character = PlayerState ? PlayerState->GetRobotCharacter() : nullptr;
	if (!Character)
	{
		return;
	}
	for (const FReplicatedMechanicalCoreState& State : Character->GetMechanicalCoreStates())
	{
		FMechanicalCoreConfig Config;
		if (State.SlotIndex >= 0 && ResolveCoreConfig(State.CoreConfigId, Config)
			&& Config.EquipmentType == RobotAttributeSystemTags::CoreEquipment_Pet
			&& !Config.PetId.IsEmpty())
		{
			OutPetIds.Add(State.SlotIndex, Config.PetId);
		}
	}
}

bool UMechanicalCoreSubsystem::GetEquippedPetCoreState(const FUniqueNetIdRepl& UserId,
	const int32 SlotIndex, FString& OutPetId, bool& bOutDamaged) const
{
	OutPetId.Reset();
	bOutDamaged = false;
	const ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	const ARobotCharacter* Character = PlayerState ? PlayerState->GetRobotCharacter() : nullptr;
	if (!Character || SlotIndex < 0)
	{
		return false;
	}
	for (const FReplicatedMechanicalCoreState& State : Character->GetMechanicalCoreStates())
	{
		if (State.SlotIndex != SlotIndex)
		{
			continue;
		}
		FMechanicalCoreConfig Config;
		if (!ResolveCoreConfig(State.CoreConfigId, Config)
			|| Config.EquipmentType != RobotAttributeSystemTags::CoreEquipment_Pet
			|| Config.PetId.IsEmpty())
		{
			return false;
		}
		OutPetId = Config.PetId;
		bOutDamaged = State.bIsDamaged;
		return true;
	}
	return false;
}

bool UMechanicalCoreSubsystem::GetPetCoreCombatProfile(const FUniqueNetIdRepl& UserId,
	const int32 SlotIndex, FGameplayTagContainer& OutDamageTypes, float& OutDamage) const
{
	OutDamageTypes.Reset();
	OutDamage = 0.0f;
	const ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	const ARobotCharacter* Character = PlayerState ? PlayerState->GetRobotCharacter() : nullptr;
	if (!Character || SlotIndex < 0)
	{
		return false;
	}
	for (const FReplicatedMechanicalCoreState& State : Character->GetMechanicalCoreStates())
	{
		if (State.SlotIndex != SlotIndex || State.bIsDamaged || State.DamageTypes.IsEmpty())
		{
			continue;
		}
		const float* PowerOutput = State.CurrentAttributes.Find(RobotAttributeTags::XAttrKey_Base_PowerOutput);
		if (!PowerOutput || !FMath::IsFinite(*PowerOutput) || *PowerOutput <= 0.0f)
		{
			return false;
		}
		for (const FGameplayTag& DamageType : State.DamageTypes)
		{
			if (DamageType.IsValid() && RobotDamageTags::IsRobotAttributeDamageType(DamageType))
			{
				OutDamageTypes.AddTag(DamageType);
			}
		}
		OutDamage = *PowerOutput;
		return !OutDamageTypes.IsEmpty();
	}
	return false;
}

void UMechanicalCoreSubsystem::GetEquippedCoreDropItems(const FUniqueNetIdRepl& UserId,
	TArray<FItemData>& OutItems)
{
	OutItems.Reset();
	const UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	if (!SaveGame)
	{
		return;
	}
	for (const FMechanicalCoreData& Core : SaveGame->EquippedCores)
	{
		if (!Core.MechanicalCoreCfgId.IsEmpty() && Core.SlotIndex >= 0)
		{
			FItemData& Item = OutItems.AddDefaulted_GetRef();
			Item.Slot = INDEX_NONE;
			Item.ItemId = Core.MechanicalCoreCfgId;
			Item.Count = 1;
			Item.Value = 0;
			Item.AttributeValues = Core.XAttribute;
		}
	}
}

void UMechanicalCoreSubsystem::BeginDeathTransfer(const FUniqueNetIdRepl& UserId, const int32 DeathDropId,
	const bool bUsesWorldSave, const FRobotWriteSaveCallback& Callback)
{
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	if (!SaveGame || DeathDropId < 0 || SaveGame->PendingDeathDropId != INDEX_NONE
		|| ActiveCoreDamageSaves.Contains(RobotPlayerIdentity::MakeKey(UserId)))
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->PendingDeathDropId = DeathDropId;
	SaveGame->bPendingDeathDropUsesWorldSave = bUsesWorldSave;
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

void UMechanicalCoreSubsystem::CommitDeathTransfer(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	if (!SaveGame || SaveGame->PendingDeathDropId == INDEX_NONE)
	{
		if (Callback) Callback(false);
		return;
	}
	const TArray<FMechanicalCoreData> OriginalCores = SaveGame->EquippedCores;
	const int32 OriginalPendingId = SaveGame->PendingDeathDropId;
	const bool bOriginalUsesWorldSave = SaveGame->bPendingDeathDropUsesWorldSave;
	SaveGame->EquippedCores.Reset();
	SaveGame->PendingDeathDropId = INDEX_NONE;
	SaveGame->bPendingDeathDropUsesWorldSave = false;
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, OriginalCores, OriginalPendingId, bOriginalUsesWorldSave, Callback](const bool bSaved)
	{
		if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get())
		{
			if (bSaved)
			{
				Subsystem->RefreshEquippedCoreRuntime(UserId);
			}
			else if (UMechanicalCoreSaveGame* CurrentSave = Subsystem->GetSaveGame<UMechanicalCoreSaveGame>(UserId))
			{
				CurrentSave->EquippedCores = OriginalCores;
				CurrentSave->PendingDeathDropId = OriginalPendingId;
				CurrentSave->bPendingDeathDropUsesWorldSave = bOriginalUsesWorldSave;
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UMechanicalCoreSubsystem::RollbackDeathTransfer(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	if (!SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->PendingDeathDropId = INDEX_NONE;
	SaveGame->bPendingDeathDropUsesWorldSave = false;
	Server_SaveSaveGame(UserId, SaveGame, Callback);
}

void UMechanicalCoreSubsystem::RecoverDeathTransfer(const FUniqueNetIdRepl& UserId, const bool bDeathDropExists,
	const FRobotWriteSaveCallback& Callback)
{
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	if (!SaveGame || SaveGame->PendingDeathDropId == INDEX_NONE)
	{
		if (Callback) Callback(SaveGame != nullptr);
		return;
	}
	if (bDeathDropExists) SaveGame->EquippedCores.Reset();
	SaveGame->PendingDeathDropId = INDEX_NONE;
	SaveGame->bPendingDeathDropUsesWorldSave = false;
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, bDeathDropExists, Callback](const bool bSaved)
	{
		if (bSaved && bDeathDropExists)
		{
			if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get()) Subsystem->RefreshEquippedCoreRuntime(UserId);
		}
		if (Callback) Callback(bSaved);
	});
}

int32 UMechanicalCoreSubsystem::GetPendingDeathDropId(const FUniqueNetIdRepl& UserId)
{
	const UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	return SaveGame ? SaveGame->PendingDeathDropId : INDEX_NONE;
}

bool UMechanicalCoreSubsystem::GetPendingDeathDropUsesWorldSave(const FUniqueNetIdRepl& UserId)
{
	const UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	return SaveGame && SaveGame->PendingDeathDropId != INDEX_NONE && SaveGame->bPendingDeathDropUsesWorldSave;
}

bool UMechanicalCoreSubsystem::Server_ApplyAttributeDamage(const FUniqueNetIdRepl& UserId,
	const FGameplayTag Attribute, const float Damage, float& OutAppliedDamage,
	bool& bOutTemporarilyBlocked)
{
	OutAppliedDamage = 0.0f;
	bOutTemporarilyBlocked = false;
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	UMechanicalCoreSaveGame* SaveGame = GetSaveGame<UMechanicalCoreSaveGame>(UserId);
	const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
	if (!UserId.IsValid() || !Attribute.IsValid() || !FMath::IsFinite(Damage) || Damage <= 0.0f
		|| !PlayerState || !PlayerState->HasAuthority() || !SaveGame)
	{
		return false;
	}
	if (ActiveCoreDamageSaves.Contains(UserKey) || !SaveGame->PendingTransactions.IsEmpty()
		|| SaveGame->PendingDeathDropId != INDEX_NONE)
	{
		bOutTemporarilyBlocked = true;
		return false;
	}

	const TArray<FMechanicalCoreData> OriginalCores = SaveGame->EquippedCores;
	TArray<int32> DamageCoreIndices;
	TArray<float> CurrentValues;
	TArray<float> Weights;
	bool bAttributeOwnedByCore = false;
	float TotalCurrent = 0.0f;
	for (int32 CoreIndex = 0; CoreIndex < SaveGame->EquippedCores.Num(); ++CoreIndex)
	{
		FMechanicalCoreData& Core = SaveGame->EquippedCores[CoreIndex];
		FMechanicalCoreConfig Config;
		if (!ResolveCoreConfig(Core.MechanicalCoreCfgId, Config))
		{
			continue;
		}
		const TMap<FGameplayTag, float> Maximums = GetConfiguredAttributes(Config);
		const float* ConfiguredMaximum = Maximums.Find(Attribute);
		if (!ConfiguredMaximum || *ConfiguredMaximum <= 0.0f)
		{
			continue;
		}
		bAttributeOwnedByCore = true;
		NormalizeCoreXAttribute(Core, Config);
		const float Current = FMath::Max(0.0f, Core.XAttribute.FindRef(Attribute));
		DamageCoreIndices.Add(CoreIndex);
		CurrentValues.Add(Current);
		Weights.Add(Config.DamageShareWeight);
		TotalCurrent = TotalCurrent > MAX_flt - Current ? MAX_flt : TotalCurrent + Current;
	}
	if (!bAttributeOwnedByCore)
	{
		return false;
	}

	TArray<float> Losses;
	if (Damage >= TotalCurrent - UE_KINDA_SMALL_NUMBER)
	{
		Losses = CurrentValues;
		OutAppliedDamage = TotalCurrent;
	}
	else
	{
		OutAppliedDamage = CalculateWeightedDamageShares(CurrentValues, Weights, Damage, Losses);
	}
	for (int32 DamageIndex = 0; DamageIndex < DamageCoreIndices.Num(); ++DamageIndex)
	{
		float& Current = SaveGame->EquippedCores[DamageCoreIndices[DamageIndex]]
			.XAttribute.FindChecked(Attribute);
		Current = FMath::Max(0.0f, Current - Losses[DamageIndex]);
	}

	if (OutAppliedDamage > UE_KINDA_SMALL_NUMBER)
	{
		ActiveCoreDamageSaves.Add(UserKey);
		RefreshEquippedCoreRuntime(UserId, false, false);
		const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
		Server_SaveSaveGame(UserId, SaveGame,
			[WeakThis, UserId, UserKey, OriginalCores](const bool bSaved)
			{
				if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get())
				{
					Subsystem->ActiveCoreDamageSaves.Remove(UserKey);
					if (!bSaved)
					{
						if (UMechanicalCoreSaveGame* CurrentSave =
							Subsystem->GetSaveGame<UMechanicalCoreSaveGame>(UserId))
						{
							CurrentSave->EquippedCores = OriginalCores;
						}
						Subsystem->RefreshEquippedCoreRuntime(UserId, false, false);
						UE_LOG(LogTemp, Error,
							TEXT("核心受损存档失败，已恢复服务器运行态。UserId=%s"), *UserId.ToString());
					}
				}
			});
	}
	return true;
}

float UMechanicalCoreSubsystem::CalculateWeightedDamageShares(const TArray<float>& CurrentValues,
	const TArray<float>& Weights, const float Damage, TArray<float>& OutLosses)
{
	OutLosses.Init(0.0f, CurrentValues.Num());
	if (CurrentValues.Num() != Weights.Num() || !FMath::IsFinite(Damage) || Damage <= 0.0f)
	{
		return 0.0f;
	}
	TArray<int32> Active;
	for (int32 Index = 0; Index < CurrentValues.Num(); ++Index)
	{
		if (FMath::IsFinite(CurrentValues[Index]) && CurrentValues[Index] > UE_KINDA_SMALL_NUMBER
			&& FMath::IsFinite(Weights[Index]) && Weights[Index] > 0.0f)
		{
			Active.Add(Index);
		}
	}
	float Remaining = Damage;
	while (Remaining > UE_KINDA_SMALL_NUMBER && !Active.IsEmpty())
	{
		double TotalWeight = 0.0;
		for (const int32 Index : Active) TotalWeight += static_cast<double>(Weights[Index]);
		if (!FMath::IsFinite(TotalWeight) || TotalWeight <= 0.0) break;
		int32 CappedPosition = INDEX_NONE;
		for (int32 Position = 0; Position < Active.Num(); ++Position)
		{
			const int32 Index = Active[Position];
			const float Available = CurrentValues[Index] - OutLosses[Index];
			const double Proposed = static_cast<double>(Remaining)
				* static_cast<double>(Weights[Index]) / TotalWeight;
			if (static_cast<double>(Available) <= Proposed + UE_KINDA_SMALL_NUMBER)
			{
				CappedPosition = Position;
				break;
			}
		}
		if (CappedPosition != INDEX_NONE)
		{
			const int32 Index = Active[CappedPosition];
			const float Applied = FMath::Min(CurrentValues[Index] - OutLosses[Index], Remaining);
			OutLosses[Index] += Applied;
			Remaining -= Applied;
			Active.RemoveAtSwap(CappedPosition);
			continue;
		}
		float Distributed = 0.0f;
		for (int32 Position = 0; Position < Active.Num(); ++Position)
		{
			const int32 Index = Active[Position];
			const float Amount = Position == Active.Num() - 1
				? Remaining - Distributed
				: static_cast<float>(static_cast<double>(Remaining)
					* static_cast<double>(Weights[Index]) / TotalWeight);
			OutLosses[Index] += Amount;
			Distributed += Amount;
		}
		Remaining = FMath::Max(0.0f, Remaining - Distributed);
	}
	return FMath::Max(0.0f, Damage - Remaining);
}

bool UMechanicalCoreSubsystem::BuildCoreItemRepairPlan(const FItemData& CoreItem,
	const TArray<FItemData>& AvailableItems, const bool bRequireFullRepair,
	FItemData& OutRepairedItem, TMap<FString, int64>& OutMaterialCosts,
	float& OutRestoredAmount) const
{
	OutRepairedItem = FItemData();
	OutMaterialCosts.Reset();
	OutRestoredAmount = 0.0f;
	if (CoreItem.ItemId.IsEmpty() || CoreItem.Count != 1 || CoreItem.Value != 0)
	{
		return false;
	}
	FMechanicalCoreConfig Config;
	if (!ResolveCoreConfig(CoreItem.ItemId, Config))
	{
		return false;
	}
	FMechanicalCoreData CoreData;
	CoreData.MechanicalCoreCfgId = CoreItem.ItemId;
	CoreData.SlotIndex = 0;
	CoreData.XAttribute = CoreItem.AttributeValues;
	NormalizeCoreXAttribute(CoreData, Config, &CoreItem.AttributeValues);

	TMap<FString, int64> RemainingMaterials;
	for (const FItemData& Item : AvailableItems)
	{
		if (Item.ItemId.IsEmpty() || Item.Count <= 0 || Item.ItemId == CoreItem.ItemId
			|| Item.Value != 0 || !Item.AttributeValues.IsEmpty())
		{
			continue;
		}
		int64& Total = RemainingMaterials.FindOrAdd(Item.ItemId);
		Total = Item.Count > MAX_int64 - Total ? MAX_int64 : Total + Item.Count;
	}
	const TMap<FGameplayTag, float> Maximums = GetConfiguredAttributes(Config);
	TArray<FGameplayTag> Attributes;
	Maximums.GetKeys(Attributes);
	Attributes.Sort([](const FGameplayTag& Left, const FGameplayTag& Right)
	{
		return Left.ToString() < Right.ToString();
	});
	bool bHasDamage = false;
	for (const FGameplayTag& Attribute : Attributes)
	{
		const float Maximum = Maximums.FindRef(Attribute);
		if (Maximum <= 0.0f) continue;
		float& Current = CoreData.XAttribute.FindOrAdd(Attribute);
		const float Missing = FMath::Max(0.0f, Maximum - Current);
		if (Missing <= UE_KINDA_SMALL_NUMBER) continue;
		bHasDamage = true;
		const FMechanicalCoreAttributeRepairConfig* Repair = Config.AttributeRepairs.Find(Attribute);
		if (!Repair || !Repair->IsValid() || Repair->MaterialItemId == CoreItem.ItemId)
		{
			if (bRequireFullRepair) return false;
			continue;
		}
		const double RawRequired = static_cast<double>(Missing)
			/ static_cast<double>(Repair->RestorePerItem);
		const int64 Required = RawRequired >= static_cast<double>(MAX_int64)
			? MAX_int64 : FMath::Max<int64>(1, FMath::CeilToInt64(RawRequired));
		int64& Available = RemainingMaterials.FindOrAdd(Repair->MaterialItemId);
		if (bRequireFullRepair && Available < Required) return false;
		const int64 Consumed = FMath::Min(Available, Required);
		if (Consumed <= 0) continue;
		Available -= Consumed;
		int64& TotalCost = OutMaterialCosts.FindOrAdd(Repair->MaterialItemId);
		if (Consumed > MAX_int64 - TotalCost)
		{
			return false;
		}
		TotalCost += Consumed;
		const float Restored = FMath::Min(Missing,
			static_cast<float>(static_cast<double>(Repair->RestorePerItem) * static_cast<double>(Consumed)));
		if (!FMath::IsFinite(Restored) || Restored <= 0.0f
			|| OutRestoredAmount > MAX_flt - Restored)
		{
			return false;
		}
		Current += Restored;
		OutRestoredAmount += Restored;
	}
	if (!bHasDamage || OutMaterialCosts.IsEmpty() || OutRestoredAmount <= UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}
	OutRepairedItem = CoreItem;
	OutRepairedItem.AttributeValues = CoreData.XAttribute;
	OutRepairedItem.Value = 0;
	return true;
}

bool UMechanicalCoreSubsystem::IsCoreRepairInputItem(const FString& ItemId) const
{
	if (ItemId.IsEmpty()) return false;
	FMechanicalCoreConfig CoreConfig;
	if (ResolveCoreConfig(ItemId, CoreConfig)) return true;
	UMechanicalCoreConfigDataAsset* ConfigAsset = GetMechanicalCoreConfigDataAsset();
	if (!ConfigAsset || !ConfigAsset->MechanicalCoreConfigs) return false;
	for (const FName RowName : ConfigAsset->MechanicalCoreConfigs->GetRowNames())
	{
		FMechanicalCoreConfig Candidate;
		if (!ConfigAsset->GetCoreConfig(RowName.ToString(), Candidate)) continue;
		for (const TPair<FGameplayTag, FMechanicalCoreAttributeRepairConfig>& Repair : Candidate.AttributeRepairs)
		{
			if (Repair.Value.MaterialItemId == ItemId) return true;
		}
	}
	return false;
}

bool UMechanicalCoreSubsystem::IsMechanicalCoreItem(const FString& ItemId) const
{
	FMechanicalCoreConfig Config;
	return !ItemId.IsEmpty() && ResolveCoreConfig(ItemId, Config);
}

void UMechanicalCoreSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(MechanicalCoreSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UMechanicalCoreSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UMechanicalCoreSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerPlayerReady.AddDynamic(this, &UMechanicalCoreSubsystem::OnServerPlayerReady);
}

void UMechanicalCoreSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	RuntimeCoresByUser.Remove(RobotPlayerIdentity::MakeKey(UserId));
	Server_LoadSaveGame(UserId, [this, UserId](const bool bWasSuccessful, UBaseSaveGame* InSaveGame)
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerLoad(UserId, MechanicalCoreSaveParticipant,
				bWasSuccessful && Cast<UMechanicalCoreSaveGame>(InSaveGame) != nullptr);
		}
	});
}

void UMechanicalCoreSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (!bLoadSucceeded) return;
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	RecoverNextTransaction(UserId, [WeakThis, UserId](const bool bRecovered)
	{
		if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get())
		{
			if (!bRecovered) UE_LOG(LogTemp, Error, TEXT("机械核心装备事务恢复失败。UserId=%s"), *UserId.ToString());
			Subsystem->RefreshEquippedCoreRuntime(UserId);
		}
	});
}

void UMechanicalCoreSubsystem::OnDataAssetsLoaded()
{
	if (!GetWorld() || !GetWorld()->GetGameState()) return;
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(Candidate);
		if (PlayerState && PlayerState->HasAuthority() && PlayerState->GetUniqueId().IsValid()
			&& Server && Server->IsPlayerReady(PlayerState->GetUniqueId()))
		{
			RefreshEquippedCoreRuntime(PlayerState->GetUniqueId());
		}
	}
}

void UMechanicalCoreSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const TWeakObjectPtr<UMechanicalCoreSubsystem> WeakThis(this);
	if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		Server->DeferUntilPlayerOffline(UserId, [WeakThis, UserId]()
		{
			if (UMechanicalCoreSubsystem* Subsystem = WeakThis.Get())
			{
				const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
				Subsystem->RuntimeCoresByUser.Remove(UserKey);
				Subsystem->ActiveCoreDamageSaves.Remove(UserKey);
			}
		});
	}
	ServerSaveGame(UserId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, MechanicalCoreSaveParticipant, bSucceeded);
		}
	});
}

