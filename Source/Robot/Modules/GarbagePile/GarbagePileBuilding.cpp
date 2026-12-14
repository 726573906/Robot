#include "GarbagePileBuilding.h"

#include "Cfgs/GarbagePileConfigDataAsset.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Items/BaseStorageComponent.h"
#include "Robot/Modules/Items/Cfgs/ItemConfig.h"
#include "Robot/Modules/Items/Cfgs/ItemTypeConfig.h"
#include "Robot/Modules/Items/Cfgs/RareConfig.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"
#include "Robot/Modules/PlayerState/SaveGame/DeathDropSaveGame.h"

AGarbagePileBuilding::AGarbagePileBuilding()
{
	if (StorageComponent) StorageComponent->Server_SetStorageSlotCount(GarbageStorageSlotCount);
}

void AGarbagePileBuilding::SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId,
	const FString& InParentUniqueId, const EBuildingState InState, const int64 InBuildStartTime,
	const int64 InBuildTime, const float InMaxHealth, const float InCurrentHealth)
{
	Super::SetData(InBuildingConfig, InUniqueId, InParentUniqueId, InState, InBuildStartTime,
		InBuildTime, InMaxHealth, InCurrentHealth);
	if (GarbagePileId.IsEmpty()) GarbagePileId = InBuildingConfig.Id;
	if (HasAuthority() && StorageComponent) StorageComponent->Server_SetStorageSlotCount(GarbageStorageSlotCount);
}

bool AGarbagePileBuilding::GetConfig(FGarbagePileConfig& OutConfig) const
{
	const UGameInstance* GameInstance = GetGameInstance();
	UDataAssetSubsystem* Assets = GameInstance ? GameInstance->GetSubsystem<UDataAssetSubsystem>() : nullptr;
	UGarbagePileConfigDataAsset* ConfigAsset = nullptr;
	return Assets && Assets->GetConfigDataAsset(
		UGarbagePileConfigDataAsset::GetGarbagePileConfigDataAssetName(), ConfigAsset)
		&& ConfigAsset && ConfigAsset->GetConfig(GarbagePileId, OutConfig);
}

int64 AGarbagePileBuilding::GetNow() const
{
	const UBuildingManagerSubsystem* Manager = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	return Manager ? Manager->GetNow() : FDateTime::UtcNow().ToUnixTimestamp();
}

bool AGarbagePileBuilding::BuildItems(const TArray<FGarbagePileItem>& ConfigItems,
	TArray<FItemData>& OutItems) const
{
	UInventorySubsystem* Inventory = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!Inventory) return false;
	OutItems.Reset();
	for (const FGarbagePileItem& ConfigItem : ConfigItems)
	{
		FItemConfig ItemConfig;
		FItemTypeConfig TypeConfig;
		FRareConfig RareConfig;
		if (!ConfigItem.IsValid() || !Inventory->GetItemConfigsByItemId(
			ConfigItem.ItemId, ItemConfig, TypeConfig, RareConfig))
		{
			return false;
		}
		int64 Remaining = ConfigItem.Count;
		const int32 MaxStack = FMath::Max(1, ItemConfig.MaxStack);
		for (FItemData& Existing : OutItems)
		{
			if (Remaining <= 0) break;
			if (Existing.ItemId != ConfigItem.ItemId || Existing.Value != ConfigItem.Value) continue;
			const int64 Added = FMath::Min<int64>(Remaining, MaxStack - Existing.Count);
			Existing.Count += Added;
			Remaining -= Added;
		}
		while (Remaining > 0)
		{
			if (OutItems.Num() >= GarbageStorageSlotCount) return false;
			FItemData& Item = OutItems.AddDefaulted_GetRef();
			Item.Slot = OutItems.Num() - 1;
			Item.ItemId = ConfigItem.ItemId;
			Item.Value = ConfigItem.Value;
			Item.Count = FMath::Min<int64>(Remaining, MaxStack);
			Remaining -= Item.Count;
		}
	}
	return true;
}

bool AGarbagePileBuilding::CanPutStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
	const int32 InventorySlot, const int32 StorageSlot, const int64 Count) const
{
	FGarbagePileConfig Config;
	UInventoryComponent* Inventory = Picker ? Picker->GetComponentByClass<UInventoryComponent>() : nullptr;
	TArray<FItemData> PlayerItems;
	if (!Storage || !Inventory || Count != 1 || StorageSlot < 0
		|| StorageSlot >= GarbageStorageSlotCount || !GetConfig(Config) || Config.EasterEggItemId.IsEmpty())
	{
		return false;
	}
	Inventory->Server_GetItems(PlayerItems);
	const FItemData* Source = PlayerItems.FindByPredicate([InventorySlot](const FItemData& Item)
	{
		return Item.Slot == InventorySlot;
	});
	return Source && Source->Count >= 1 && Source->ItemId == Config.EasterEggItemId;
}

void AGarbagePileBuilding::PrepareStorageDataAfterTransfer(FStorageItemDatas& Data,
	const FStorageTransferJournal& Journal) const
{
	FGarbagePileConfig Config;
	if (!GetConfig(Config))
	{
		return;
	}
	Data.GarbagePileId = GarbagePileId;
	if (Journal.bDeposit && Journal.ItemId == Config.EasterEggItemId
		&& Data.GarbageEggTriggerCount < Config.EasterEggTriggerCount)
	{
		Data.bGarbageInitialized = true;
		Data.GarbageEggPutUnixSeconds = GetNow();
	}
	if (!Journal.bDeposit && Data.ItemDatas.IsEmpty())
	{
		Data.GarbageLastEmptyInteractionUnixSeconds = GetNow();
		Data.GarbageEggPutUnixSeconds = 0;
	}
}

bool AGarbagePileBuilding::Server_OpenStorage(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
	const TFunction<void(bool)>& Callback)
{
	FGarbagePileConfig Config;
	UPlayerStateSubsystem* PlayerState = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>() : nullptr;
	UServerSubsystem* Server = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!HasAuthority() || !Storage || !Picker || !Picker->HasAuthority()
		|| !Picker->CanPerformGameplayActions() || !Picker->GetUniqueId().IsValid()
		|| !Storage->Server_IsWithinAccessRange(Picker->GetPawn()) || !PlayerState || !Server
		|| !Server->IsPlayerReady(Picker->GetUniqueId()) || !GetConfig(Config))
	{
		return false;
	}
	TArray<FItemData> InitialItems;
	TArray<FItemData> EggItems;
	if (!BuildItems(Config.Items, InitialItems) || !BuildItems(Config.EasterEggRewards, EggItems))
	{
		return false;
	}
	const int64 Now = GetNow();
	return PlayerState->Server_UpdateBuildingStorage(Storage,
		[this, Config, InitialItems, EggItems, Now](FStorageItemDatas& Data)
		{
			if (!Data.GarbagePileId.IsEmpty() && Data.GarbagePileId != GarbagePileId) return false;
			Data.GarbagePileId = GarbagePileId;
			Data.bOpened = true;
			if (!Data.bGarbageInitialized)
			{
				Data.ItemDatas = InitialItems;
				Data.bGarbageInitialized = true;
				Data.GarbageLastEmptyInteractionUnixSeconds = Data.ItemDatas.IsEmpty() ? Now : 0;
				return true;
			}
			if (Data.GarbageEggPutUnixSeconds > 0
				&& Data.GarbageEggTriggerCount < Config.EasterEggTriggerCount
				&& Now - Data.GarbageEggPutUnixSeconds >= Config.EasterEggTriggerIntervalSeconds)
			{
				Data.ItemDatas = EggItems;
				Data.GarbageEggPutUnixSeconds = 0;
				++Data.GarbageEggTriggerCount;
				Data.GarbageLastEmptyInteractionUnixSeconds = Data.ItemDatas.IsEmpty() ? Now : 0;
				return true;
			}
			if (!Data.ItemDatas.IsEmpty()) return true;
			if (Data.GarbageLastEmptyInteractionUnixSeconds <= 0)
			{
				Data.GarbageLastEmptyInteractionUnixSeconds = Now;
				return true;
			}
			if (Now - Data.GarbageLastEmptyInteractionUnixSeconds >= Config.RefreshIntervalSeconds)
			{
				Data.ItemDatas = InitialItems;
				Data.GarbageLastEmptyInteractionUnixSeconds = Data.ItemDatas.IsEmpty() ? Now : 0;
			}
			return true;
		}, Callback);
}
