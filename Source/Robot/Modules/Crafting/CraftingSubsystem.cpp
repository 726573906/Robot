#include "CraftingSubsystem.h"

#include "CraftingComponent.h"
#include "Data/CraftingConfigDataAsset.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Buildings/CoreRepair/CoreRepairBuilding.h"
#include "Robot/Modules/Buildings/AttributeRepair/AttributeRepairBuilding.h"
#include "Robot/Modules/Buildings/Repair/RobotRepairTags.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Modules/Player/PlayerDataSubsystem.h"
#include "Robot/Modules/Crafting/SaveGame/CraftingSaveGame.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/RobotLogChannels.h"
#include "TimerManager.h"

namespace
{
	const FName CraftingSaveParticipant(TEXT("Crafting"));

	/** 判断两个有状态物品是否为同一个槽位中的同一实例快照。 */
	bool AreItemSnapshotsEqual(const FItemData& Left, const FItemData& Right)
	{
		return Left.Slot == Right.Slot && Left.ItemId.Equals(Right.ItemId, ESearchCase::CaseSensitive)
			&& Left.Count == Right.Count && Left.Value == Right.Value
			&& Left.AttributeValues.OrderIndependentCompareEqual(Right.AttributeValues);
	}

	void ResetProcess(FCraftingBuildingData& Data)
	{
		Data.Process = FCraftingProcessData();
	}
}

FString UCraftingSubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	if (UserId.IsValid())
	{
		return Super::GetSaveOwnerKey(UserId);
	}
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (const UWorldContextSubsystem* Session = GameInstance->GetSubsystem<UWorldContextSubsystem>())
		{
			const FString WorldNamespace = Session->GetWorldSaveNamespace();
			return WorldNamespace.IsEmpty() ? FString() : FString::Printf(TEXT("World_%s"), *WorldNamespace);
		}
	}
	return FString();
}

ERobotSaveScope UCraftingSubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return UserId.IsValid() ? ERobotSaveScope::Player : ERobotSaveScope::World;
}

void UCraftingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UCraftingSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(CompletionTimer);
		World->GetTimerManager().ClearTimer(PendingTransferRecoveryTimer);
	}
	RegisteredComponents.Empty();
	PendingRegistrationComponents.Empty();
	PendingLoadPlayers.Empty();
	PendingCraftingInitializationIds.Empty();
	CommittingCraftingIds.Empty();
	DiscardedCraftingIds.Empty();
	ApplyingPlayerRepairIds.Empty();
	PersistedRemovedCraftingIds.Empty();
	bGlobalConfigurationReported = false;
	Super::Deinitialize();
}

void UCraftingSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* Server = Collection.InitializeDependency<UServerSubsystem>();
	Server->RegisterSaveParticipant(CraftingSaveParticipant);
	Server->OnServerStartGame.AddDynamic(this, &UCraftingSubsystem::OnServerStartGame);
	Server->OnServerQuitGame.AddDynamic(this, &UCraftingSubsystem::OnServerQuitGame);
}

void UCraftingSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	if (!UserId.IsValid())
	{
		return;
	}
	if (!bGlobalConfigurationReported)
	{
		bGlobalConfigurationReported = true;
		FString ConfigurationError;
		if (!ValidateGlobalConfiguration(ConfigurationError))
		{
			UE_LOG(LogRobot, Error, TEXT("建筑合成全局配置无效：%s"), *ConfigurationError);
		}
	}
	PendingLoadPlayers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
	if (bWorldSaveReady)
	{
		CompletePendingLoads(true);
		return;
	}
	if (bWorldLoadInProgress)
	{
		return;
	}
	bWorldLoadInProgress = true;
	const FUniqueNetIdRepl WorldSaveId;
	Server_LoadSaveGame(WorldSaveId, [this, WorldSaveId](const bool bLoaded, const bool bSaveNotFound, UBaseSaveGame* SaveGame)
	{
		bWorldLoadInProgress = false;
		if (!bLoaded)
		{
			// 区分首次运行与损坏文件：损坏文件先隔离再建空存档，避免空档覆盖原文件。
			EnsureSaveGameAfterLoad(WorldSaveId, bLoaded, bSaveNotFound);
		}
		else if (!Cast<UCraftingSaveGame>(SaveGame) && !GetSaveGame<UCraftingSaveGame>(WorldSaveId))
		{
			InitSaveGame(WorldSaveId);
		}
		bWorldSaveReady = GetSaveGame<UCraftingSaveGame>(WorldSaveId) != nullptr;
		if (bWorldSaveReady)
		{
			Init(WorldSaveId);
			RecoverPendingTransfers();
			if (UWorld* World = GetWorld())
			{
				World->GetTimerManager().SetTimer(CompletionTimer, this,
					&UCraftingSubsystem::CheckCompletedCrafting, 0.5f, true);
			}
		}
		CompletePendingLoads(bWorldSaveReady);
	});
}

void UCraftingSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	const FUniqueNetIdRepl WorldSaveId;
	ServerSaveGame(WorldSaveId, [this, UserId](const bool bSaved)
	{
		if (UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			Server->CompletePlayerSave(UserId, CraftingSaveParticipant, bSaved);
		}
	});
}

void UCraftingSubsystem::CompletePendingLoads(const bool bSucceeded)
{
	UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const TMap<FString, FUniqueNetIdRepl> Players = PendingLoadPlayers;
	PendingLoadPlayers.Empty();
	if (!Server)
	{
		return;
	}
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : Players)
	{
		Server->CompletePlayerLoad(Pair.Value, CraftingSaveParticipant, bSucceeded);
	}
}

FString UCraftingSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_Crafting);
}

TSubclassOf<UBaseSaveGame> UCraftingSubsystem::GetSaveGameClass()
{
	return UCraftingSaveGame::StaticClass();
}

void UCraftingSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	InitializeRegisteredComponents();
}

void UCraftingSubsystem::RegisterCraftingComponent(UCraftingComponent* Component)
{
	if (!IsValid(Component) || !Component->HasAuthority() || Component->GetNetMode() == NM_Client)
	{
		return;
	}
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	if (BuildingUniqueId.IsEmpty())
	{
		PendingRegistrationComponents.Add(Component);
		return;
	}
	PendingRegistrationComponents.Remove(TWeakObjectPtr<UCraftingComponent>(Component));
	if (Component->CraftingGroup.IsNone())
	{
		UE_LOG(LogTemp, Error, TEXT("建筑合成组件未配置 CraftingGroup。BuildingUniqueId=%s"), *BuildingUniqueId);
		return;
	}
	FString ConfigurationError;
	if (!Component->ValidateConfiguration(ConfigurationError))
	{
		UE_LOG(LogRobot, Error, TEXT("建筑功能配置无效：BuildingUniqueId=%s Component=%s Error=%s"), *BuildingUniqueId, *GetNameSafe(Component), *ConfigurationError);
	}
	if (const TWeakObjectPtr<UCraftingComponent>* Existing = RegisteredComponents.Find(BuildingUniqueId))
	{
		if (Existing->IsValid() && Existing->Get() != Component)
		{
			UE_LOG(LogTemp, Error, TEXT("同一建筑存在多个合成组件，后注册组件已禁用。BuildingUniqueId=%s"),
				*BuildingUniqueId);
			return;
		}
	}
	RegisteredComponents.Add(BuildingUniqueId, Component);
	if (bWorldSaveReady)
	{
		InitializeComponent(Component);
	}
}

void UCraftingSubsystem::UnregisterCraftingComponent(UCraftingComponent* Component)
{
	PendingRegistrationComponents.Remove(TWeakObjectPtr<UCraftingComponent>(Component));
	if (!Component)
	{
		return;
	}
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	if (const TWeakObjectPtr<UCraftingComponent>* Existing = RegisteredComponents.Find(BuildingUniqueId))
	{
		if (Existing->Get() == Component)
		{
			RegisteredComponents.Remove(BuildingUniqueId);
		}
	}
}

void UCraftingSubsystem::InitializeRegisteredComponents()
{
	TArray<TWeakObjectPtr<UCraftingComponent>> Pending;
	Pending.Reserve(PendingRegistrationComponents.Num());
	for (const TWeakObjectPtr<UCraftingComponent>& WeakComponent : PendingRegistrationComponents)
	{
		Pending.Add(WeakComponent);
	}
	for (const TWeakObjectPtr<UCraftingComponent>& WeakComponent : Pending)
	{
		if (UCraftingComponent* Component = WeakComponent.Get())
		{
			RegisterCraftingComponent(Component);
		}
		else
		{
			PendingRegistrationComponents.Remove(WeakComponent);
		}
	}
	const TMap<FString, TWeakObjectPtr<UCraftingComponent>> Components = RegisteredComponents;
	for (const TPair<FString, TWeakObjectPtr<UCraftingComponent>>& Pair : Components)
	{
		if (UCraftingComponent* Component = Pair.Value.Get())
		{
			InitializeComponent(Component);
		}
		else
		{
			RegisteredComponents.Remove(Pair.Key);
		}
	}
}

void UCraftingSubsystem::InitializeComponent(UCraftingComponent* Component)
{
	if (!bWorldSaveReady || !IsValid(Component) || !Component->HasAuthority())
	{
		return;
	}
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	if (BuildingUniqueId.IsEmpty() || Component->CraftingGroup.IsNone())
	{
		PendingRegistrationComponents.Add(Component);
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		return;
	}
	FCraftingBuildingData Data;
	if (SaveGame->GetCraftingData(BuildingUniqueId, Data))
	{
		bool bDataChanged = false;
		if (Data.CraftingGroup != Component->CraftingGroup)
		{
			Data.CraftingGroup = Component->CraftingGroup;
			ResetProcess(Data);
			bDataChanged = true;
		}
		int32 RequiredInventorySize = Component->Server_GetCraftingInventorySize();
		for (const FItemData& Item : Data.ItemDatas)
		{
			RequiredInventorySize = FMath::Max(RequiredInventorySize, Item.Slot + 1);
		}
		RequiredInventorySize = FMath::Clamp(RequiredInventorySize, 1, 1000);
		if (Data.InventorySize != RequiredInventorySize)
		{
			Data.InventorySize = RequiredInventorySize;
			bDataChanged = true;
		}
		if (bDataChanged)
		{
			SaveGame->SetCraftingData(Data);
			Server_SaveSaveGame(WorldSaveId, SaveGame, FRobotWriteSaveCallback());
		}
		Component->Server_Init(Data);
		return;
	}
	if (PendingCraftingInitializationIds.Contains(BuildingUniqueId))
	{
		return;
	}
	Data.BuildingUniqueId = BuildingUniqueId;
	Data.CraftingGroup = Component->CraftingGroup;
	Data.InventorySize = Component->Server_GetCraftingInventorySize();
	SaveGame->SetCraftingData(Data);
	PendingCraftingInitializationIds.Add(BuildingUniqueId);
	const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
	const TWeakObjectPtr<UCraftingComponent> WeakComponent(Component);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakComponent, WorldSaveId, BuildingUniqueId](const bool bSaved)
		{
			UCraftingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			Subsystem->PendingCraftingInitializationIds.Remove(BuildingUniqueId);
			if (Subsystem->DiscardedCraftingIds.Contains(BuildingUniqueId))
			{
				Subsystem->DiscardedCraftingIds.Remove(BuildingUniqueId);
				return;
			}
			UCraftingSaveGame* CurrentSave = Subsystem->GetSaveGame<UCraftingSaveGame>(WorldSaveId);
			FCraftingBuildingData CurrentData;
			if (!bSaved || !CurrentSave || !CurrentSave->GetCraftingData(BuildingUniqueId, CurrentData))
			{
				if (CurrentSave)
				{
					FCraftingBuildingData Removed;
					CurrentSave->RemoveCraftingData(BuildingUniqueId, Removed);
				}
				return;
			}
			if (UCraftingComponent* CurrentComponent = WeakComponent.Get())
			{
				CurrentComponent->Server_Init(CurrentData);
			}
		});
}

void UCraftingSubsystem::Server_SaveComponentSnapshot(UCraftingComponent* Component)
{
	if (!bWorldSaveReady || !IsValid(Component) || !Component->Server_IsInitialized())
	{
		return;
	}
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	if (CommittingCraftingIds.Contains(BuildingUniqueId))
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	if (UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId))
	{
		FCraftingBuildingData Data;
		if (SaveGame->GetCraftingData(BuildingUniqueId, Data))
		{
			Component->Server_GetItems(Data.ItemDatas);
			SaveGame->SetCraftingData(Data);
			ServerSaveGame(WorldSaveId);
		}
	}
}

bool UCraftingSubsystem::GetRecipeConfig(const FString& RecipeId, const FName Group,
	FCraftingRecipeConfig& OutRecipe) const
{
	UCraftingConfigDataAsset* Config = const_cast<UCraftingSubsystem*>(this)->GetCraftingConfigDataAsset();
	return Config && Config->GetRecipe(RecipeId, Group, OutRecipe) && IsRecipeValid(OutRecipe);
}

void UCraftingSubsystem::GetRecipesForGroup(const FName Group, TArray<FCraftingRecipeConfig>& OutRecipes) const
{
	OutRecipes.Reset();
	UCraftingConfigDataAsset* Config = const_cast<UCraftingSubsystem*>(this)->GetCraftingConfigDataAsset();
	if (!Config)
	{
		return;
	}
	TArray<FCraftingRecipeConfig> Recipes;
	Config->GetRecipesForGroup(Group, Recipes);
	for (const FCraftingRecipeConfig& Recipe : Recipes)
	{
		if (IsRecipeValid(Recipe))
		{
			OutRecipes.Add(Recipe);
		}
	}
}

bool UCraftingSubsystem::ValidateGlobalConfiguration(FString& OutError) const
{
	OutError.Reset();
	UCraftingConfigDataAsset* Configuration = const_cast<UCraftingSubsystem*>(this)->GetCraftingConfigDataAsset();
	if (!Configuration)
	{
		OutError = TEXT("缺少主资产 RobotCraftingConfigDataAsset。");
		return false;
	}
	if (!Configuration->ValidateConfiguration(OutError))
	{
		return false;
	}
	const TArray<FName> RequiredGroups = {TEXT("CoreCrafting"), TEXT("SolarEnergy"), TEXT("BuildingFabrication")};
	for (const FName RequiredGroup : RequiredGroups)
	{
		TArray<FCraftingRecipeConfig> Recipes;
		Configuration->GetRecipesForGroup(RequiredGroup, Recipes);
		if (Recipes.IsEmpty())
		{
			OutError = FString::Printf(TEXT("必需配方分组为空：%s。"), *RequiredGroup.ToString());
			return false;
		}
		for (const FCraftingRecipeConfig& Recipe : Recipes)
		{
			if (!IsRecipeValid(Recipe))
			{
				OutError = FString::Printf(TEXT("配方引用了不存在或无效的道具配置：%s。"), *Recipe.Id);
				return false;
			}
		}
	}
	return true;
}

bool UCraftingSubsystem::IsRecipeValid(const FCraftingRecipeConfig& Recipe) const
{
	if (Recipe.Id.IsEmpty() || Recipe.Group.IsNone() || Recipe.Materials.IsEmpty()
		|| !Recipe.Result.IsValid() || Recipe.DurationSeconds < 0)
	{
		return false;
	}
	TSet<FString> MaterialKeys;
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!Inventory)
	{
		return false;
	}
	for (const FCraftingRecipeItem& Material : Recipe.Materials)
	{
		FItemConfig ItemConfig;
		FItemTypeConfig ItemTypeConfig;
		FRareConfig RareConfig;
		const FString Key = FString::Printf(TEXT("%s|%d"), *Material.ItemId, Material.Value);
		if (!Material.IsValid() || MaterialKeys.Contains(Key)
			|| !Inventory->GetItemConfigsByItemId(Material.ItemId, ItemConfig, ItemTypeConfig, RareConfig))
		{
			return false;
		}
		MaterialKeys.Add(Key);
	}
	FItemConfig ResultConfig;
	FItemTypeConfig ResultType;
	FRareConfig ResultRare;
	return Inventory->GetItemConfigsByItemId(Recipe.Result.ItemId, ResultConfig, ResultType, ResultRare);
}

bool UCraftingSubsystem::HasRecipeMaterials(const TArray<FItemData>& Items,
	const FCraftingRecipeConfig& Recipe) const
{
	for (const FCraftingRecipeItem& Material : Recipe.Materials)
	{
		int64 Total = 0;
		for (const FItemData& Item : Items)
		{
			if (Item.ItemId.Equals(Material.ItemId, ESearchCase::CaseSensitive) && Item.Value == Material.Value
				&& Item.Count > 0)
			{
				Total = Item.Count > MAX_int64 - Total ? MAX_int64 : Total + Item.Count;
			}
		}
		if (Total < Material.Count)
		{
			return false;
		}
	}
	return true;
}

bool UCraftingSubsystem::ApplyRecipe(TArray<FItemData>& Items, const int32 InventorySize,
	const FCraftingRecipeConfig& Recipe) const
{
	if (!HasRecipeMaterials(Items, Recipe))
	{
		return false;
	}
	TArray<FItemData> Updated = Items;
	for (const FCraftingRecipeItem& Material : Recipe.Materials)
	{
		int64 Remaining = Material.Count;
		for (int32 Index = Updated.Num() - 1; Index >= 0 && Remaining > 0; --Index)
		{
			FItemData& Item = Updated[Index];
			if (!Item.ItemId.Equals(Material.ItemId, ESearchCase::CaseSensitive) || Item.Value != Material.Value)
			{
				continue;
			}
			const int64 Removed = FMath::Min(Remaining, Item.Count);
			Item.Count -= Removed;
			Remaining -= Removed;
			if (Item.Count == 0)
			{
				Updated.RemoveAt(Index);
			}
		}
		if (Remaining > 0)
		{
			return false;
		}
	}

	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	const int32 MaxStack = Inventory ? Inventory->GetItemMaxStack(Recipe.Result.ItemId) : 0;
	int64 RemainingResult = Recipe.Result.Count;
	for (FItemData& Item : Updated)
	{
		if (!Item.ItemId.Equals(Recipe.Result.ItemId, ESearchCase::CaseSensitive)
			|| Item.Value != Recipe.Result.Value || Item.Count <= 0)
		{
			continue;
		}
		const int64 Capacity = MaxStack > 0
			? FMath::Max<int64>(0, static_cast<int64>(MaxStack) - Item.Count) : RemainingResult;
		const int64 Added = FMath::Min(RemainingResult, Capacity);
		Item.Count += Added;
		RemainingResult -= Added;
		if (RemainingResult == 0)
		{
			break;
		}
	}
	while (RemainingResult > 0)
	{
		TSet<int32> UsedSlots;
		for (const FItemData& Item : Updated)
		{
			UsedSlots.Add(Item.Slot);
		}
		int32 EmptySlot = INDEX_NONE;
		for (int32 Slot = 0; Slot < FMath::Max(1, InventorySize); ++Slot)
		{
			if (!UsedSlots.Contains(Slot))
			{
				EmptySlot = Slot;
				break;
			}
		}
		if (EmptySlot == INDEX_NONE)
		{
			return false;
		}
		FItemData Result;
		Result.Slot = EmptySlot;
		Result.ItemId = Recipe.Result.ItemId;
		Result.Value = Recipe.Result.Value;
		Result.Count = MaxStack > 0 ? FMath::Min<int64>(RemainingResult, MaxStack) : RemainingResult;
		Updated.Add(Result);
		RemainingResult -= Result.Count;
	}
	Items = MoveTemp(Updated);
	return true;
}

bool UCraftingSubsystem::Client_CanStartCrafting(const UCraftingComponent* Component,
	const FString& RecipeId) const
{
	FString ConfigurationError;
	if (!IsValid(Component) || !Component->ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	if (Component->IsA<UCoreRepairComponent>() || Component->IsA<UPlayerAttributeRepairComponent>())
	{
		return false;
	}
	FCraftingRecipeConfig Recipe;
	return GetRecipeConfig(RecipeId, Component->CraftingGroup, Recipe)
		&& HasRecipeMaterials(Component->ItemDatas.ItemDatas, Recipe);
}

bool UCraftingSubsystem::IsInputItemAllowed(const UCraftingComponent* Component, const FItemData& Item) const
{
	if (!IsValid(Component) || Item.ItemId.IsEmpty() || Item.Count <= 0)
	{
		return false;
	}
	if (Component->IsA<UCoreRepairComponent>())
	{
		const UMechanicalCoreSubsystem* MechanicalCore = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
		return MechanicalCore && MechanicalCore->IsCoreRepairInputItem(Item.ItemId)
			&& (MechanicalCore->IsMechanicalCoreItem(Item.ItemId)
				|| (Item.Value == 0 && Item.AttributeValues.IsEmpty()));
	}
	if (const UPlayerAttributeRepairComponent* AttributeRepair =
		Cast<UPlayerAttributeRepairComponent>(Component))
	{
		for (const TPair<FGameplayTag, FPlayerAttributeRepairRule>& Pair
			: AttributeRepair->AttributeRepairRules)
		{
			if (Pair.Value.IsValid() && Pair.Value.MaterialItemId == Item.ItemId
				&& Pair.Value.MaterialValue == Item.Value && Item.AttributeValues.IsEmpty())
			{
				return true;
			}
		}
		return false;
	}
	return IsAllowedMaterial(Component->CraftingGroup, Item.ItemId, Item.Value);
}

bool UCraftingSubsystem::Client_CanStartCoreRepair(const UCoreRepairComponent* Component,
	const int32 CoreSlot) const
{
	FString ConfigurationError;
	if (!IsValid(Component) || !Component->Client_IsInitialized() || Component->IsCrafting()
		|| CoreSlot < 0 || Component->BaseRepairSeconds < 0
		|| !FMath::IsFinite(Component->SecondsPerRestoredPoint)
		|| Component->SecondsPerRestoredPoint < 0.0f || Component->MaxRepairSeconds < 0
		|| !Component->ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	const TArray<FItemData> Items = Component->GetCraftingItems();
	const FItemData* CoreItem = Items.FindByPredicate([CoreSlot](const FItemData& Item)
	{
		return Item.Slot == CoreSlot;
	});
	const UMechanicalCoreSubsystem* MechanicalCore = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
	FItemData Result;
	TMap<FString, int64> Costs;
	float Restored = 0.0f;
	return CoreItem && MechanicalCore && MechanicalCore->BuildCoreItemRepairPlan(
		*CoreItem, Items, Component->bRequireFullRepair, Result, Costs, Restored);
}

bool UCraftingSubsystem::Client_CanStartPlayerAttributeRepair(
	const UPlayerAttributeRepairComponent* Component, const ARobotPlayerState* PlayerState,
	const FGameplayTag Attribute, const int64 MaterialCount) const
{
	FString ConfigurationError;
	if (!IsValid(Component) || !Component->Client_IsInitialized() || Component->IsCrafting()
		|| !IsValid(PlayerState) || !Attribute.IsValid() || MaterialCount <= 0
		|| !Component->ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	const FPlayerAttributeRepairRule* Rule = Component->FindRepairRule(Attribute);
	const URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent();
	if (!Rule || !Rule->IsValid() || !ASC || !ASC->CanPerformGameplayActions())
	{
		return false;
	}
	const float Maximum = ASC->GetPlayerBaseAttributeLimit(Attribute);
	const float Current = ASC->GetPlayerBaseAttributeValue(Attribute);
	if (Current >= Maximum - UE_KINDA_SMALL_NUMBER) return false;
	int64 Available = 0;
	for (const FItemData& Item : Component->GetCraftingItems())
	{
		if (Item.ItemId == Rule->MaterialItemId && Item.Value == Rule->MaterialValue
			&& Item.AttributeValues.IsEmpty() && Item.Count > 0)
		{
			Available = Item.Count > MAX_int64 - Available ? MAX_int64 : Available + Item.Count;
		}
	}
	const int64 RuleLimit = Rule->MaxMaterialPerTask > 0
		? Rule->MaxMaterialPerTask : MAX_int64;
	return Available > 0 && FMath::Min(MaterialCount, RuleLimit) > 0;
}

bool UCraftingSubsystem::Server_StartCoreRepair(UCoreRepairComponent* Component,
	ARobotPlayerState* PlayerState, const int32 CoreSlot)
{
	FString ConfigurationError;
	if (!bWorldSaveReady || !IsValid(Component) || !IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !PlayerState->CanPerformGameplayActions()
		|| !Component->Server_IsWithinAccessRange(PlayerState->GetPawn()) || CoreSlot < 0
		|| Component->BaseRepairSeconds < 0 || Component->SecondsPerRestoredPoint < 0.0f
		|| !FMath::IsFinite(Component->SecondsPerRestoredPoint) || Component->MaxRepairSeconds < 0
		|| !Component->ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	const UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	FCraftingBuildingData Original;
	FCraftingTransferJournal Pending;
	if (!UserId.IsValid() || !Server || !Server->IsPlayerReady(UserId) || !SaveGame
		|| RegisteredComponents.FindRef(BuildingUniqueId).Get() != Component
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| SaveGame->GetPendingTransfer(BuildingUniqueId, Pending)
		|| !SaveGame->GetCraftingData(BuildingUniqueId, Original) || Original.Process.IsActive()
		|| Original.CraftingGroup != Component->CraftingGroup)
	{
		return false;
	}
	const FItemData* CoreItem = Original.ItemDatas.FindByPredicate([CoreSlot](const FItemData& Item)
	{
		return Item.Slot == CoreSlot;
	});
	UMechanicalCoreSubsystem* MechanicalCore = GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>();
	FItemData RepairedItem;
	TMap<FString, int64> MaterialCosts;
	float RestoredAmount = 0.0f;
	if (!CoreItem || !MechanicalCore || !MechanicalCore->BuildCoreItemRepairPlan(
		*CoreItem, Original.ItemDatas, Component->bRequireFullRepair,
		RepairedItem, MaterialCosts, RestoredAmount))
	{
		return false;
	}
	const double RawExtraSeconds = static_cast<double>(RestoredAmount)
		* static_cast<double>(FMath::Max(0.0f, Component->SecondsPerRestoredPoint));
	const int64 ExtraSeconds = RawExtraSeconds >= static_cast<double>(MAX_int64)
		? MAX_int64 : FMath::Max<int64>(0, FMath::CeilToInt64(RawExtraSeconds));
	int64 Duration = ExtraSeconds > MAX_int64 - Component->BaseRepairSeconds
		? MAX_int64 : Component->BaseRepairSeconds + ExtraSeconds;
	Duration = FMath::Max<int64>(1, Duration);
	if (Component->MaxRepairSeconds > 0) Duration = FMath::Min(Duration, Component->MaxRepairSeconds);
	const UBuildingManagerSubsystem* BuildingManager = GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>();
	const int64 Now = BuildingManager ? BuildingManager->GetNow() : FDateTime::UtcNow().ToUnixTimestamp();
	if (Duration > MAX_int64 - Now) return false;

	FCraftingBuildingData Updated = Original;
	Updated.Process.ProcessType = RobotRepairTags::RepairType_CoreItem;
	Updated.Process.InitiatorUserId = UserId;
	Updated.Process.TargetSlot = CoreSlot;
	Updated.Process.SourceItem = *CoreItem;
	Updated.Process.ResultItem = RepairedItem;
	Updated.Process.ResultItem.Slot = CoreSlot;
	Updated.Process.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Updated.Process.StartUnixSeconds = Now;
	Updated.Process.FinishUnixSeconds = Now + Duration;
	TArray<FString> MaterialIds;
	MaterialCosts.GetKeys(MaterialIds);
	MaterialIds.Sort();
	for (const FString& MaterialId : MaterialIds)
	{
		FCraftingProcessMaterial& Material = Updated.Process.Materials.AddDefaulted_GetRef();
		Material.ItemId = MaterialId;
		Material.Count = MaterialCosts.FindRef(MaterialId);
	}
	CommitCraftingData(Original, Updated);
	return true;
}

bool UCraftingSubsystem::Server_StartPlayerAttributeRepair(UPlayerAttributeRepairComponent* Component,
	ARobotPlayerState* PlayerState, const FGameplayTag Attribute, const int64 MaterialCount)
{
	FString ConfigurationError;
	if (!bWorldSaveReady || !IsValid(Component) || !IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !PlayerState->CanPerformGameplayActions()
		|| !Component->Server_IsWithinAccessRange(PlayerState->GetPawn())
		|| !Attribute.IsValid() || MaterialCount <= 0
		|| !Component->ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	const FPlayerAttributeRepairRule* Rule = Component->FindRepairRule(Attribute);
	URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent();
	if (!Rule || !Rule->IsValid() || !ASC || !Attribute.IsValid()) return false;
	const float Maximum = ASC->GetPlayerBaseAttributeLimit(Attribute);
	const float Current = FMath::Clamp(ASC->GetPlayerBaseAttributeValue(Attribute), 0.0f, Maximum);
	const float Missing = FMath::Max(0.0f, Maximum - Current);
	if (Missing <= UE_KINDA_SMALL_NUMBER) return false;

	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	const UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	FCraftingBuildingData Original;
	FCraftingTransferJournal Pending;
	if (!UserId.IsValid() || !Server || !Server->IsPlayerReady(UserId) || !SaveGame
		|| RegisteredComponents.FindRef(BuildingUniqueId).Get() != Component
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| SaveGame->GetPendingTransfer(BuildingUniqueId, Pending)
		|| !SaveGame->GetCraftingData(BuildingUniqueId, Original) || Original.Process.IsActive()
		|| Original.CraftingGroup != Component->CraftingGroup)
	{
		return false;
	}
	int64 Available = 0;
	for (const FItemData& Item : Original.ItemDatas)
	{
		if (Item.ItemId == Rule->MaterialItemId && Item.Value == Rule->MaterialValue
			&& Item.AttributeValues.IsEmpty() && Item.Count > 0)
		{
			Available = Item.Count > MAX_int64 - Available ? MAX_int64 : Available + Item.Count;
		}
	}
	const double RawUseful = static_cast<double>(Missing) / static_cast<double>(Rule->RestorePerItem);
	const int64 UsefulCount = RawUseful >= static_cast<double>(MAX_int64)
		? MAX_int64 : FMath::Max<int64>(1, FMath::CeilToInt64(RawUseful));
	const int64 RuleLimit = Rule->MaxMaterialPerTask > 0 ? Rule->MaxMaterialPerTask : MAX_int64;
	const int64 ConsumedCount = FMath::Min(FMath::Min(MaterialCount, RuleLimit),
		FMath::Min(Available, UsefulCount));
	if (ConsumedCount <= 0) return false;
	const float RestoreAmount = FMath::Min(Missing,
		static_cast<float>(static_cast<double>(Rule->RestorePerItem) * static_cast<double>(ConsumedCount)));
	const int64 ExtraDuration = Rule->DurationPerItemSeconds > 0
		&& ConsumedCount > MAX_int64 / Rule->DurationPerItemSeconds
		? MAX_int64 : ConsumedCount * Rule->DurationPerItemSeconds;
	int64 Duration = ExtraDuration > MAX_int64 - Rule->BaseDurationSeconds
		? MAX_int64 : Rule->BaseDurationSeconds + ExtraDuration;
	Duration = FMath::Max<int64>(1, Duration);
	if (Rule->MaxDurationSeconds > 0) Duration = FMath::Min(Duration, Rule->MaxDurationSeconds);
	const UBuildingManagerSubsystem* BuildingManager = GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>();
	const int64 Now = BuildingManager ? BuildingManager->GetNow() : FDateTime::UtcNow().ToUnixTimestamp();
	if (Duration > MAX_int64 - Now) return false;

	FCraftingBuildingData Updated = Original;
	Updated.Process.ProcessType = RobotRepairTags::RepairType_PlayerAttribute;
	Updated.Process.InitiatorUserId = UserId;
	Updated.Process.TargetAttribute = Attribute;
	Updated.Process.RestoreAmount = RestoreAmount;
	Updated.Process.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Updated.Process.StartUnixSeconds = Now;
	Updated.Process.FinishUnixSeconds = Now + Duration;
	FCraftingProcessMaterial& Material = Updated.Process.Materials.AddDefaulted_GetRef();
	Material.ItemId = Rule->MaterialItemId;
	Material.Count = ConsumedCount;
	Material.Value = Rule->MaterialValue;
	CommitCraftingData(Original, Updated);
	return true;
}

bool UCraftingSubsystem::Server_StartCrafting(UCraftingComponent* Component, ARobotPlayerState* PlayerState,
	const FString& RecipeId)
{
	FString ConfigurationError;
	if (!bWorldSaveReady || !IsValid(Component) || !IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| Component->IsA<UCoreRepairComponent>() || Component->IsA<UPlayerAttributeRepairComponent>()
		|| !Component->Server_IsWithinAccessRange(PlayerState->GetPawn()) || RecipeId.IsEmpty()
		|| !Component->ValidateConfiguration(ConfigurationError))
	{
		return false;
	}
	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	if (!UserId.IsValid() || !Server || !Server->IsPlayerReady(UserId)
		|| RegisteredComponents.FindRef(BuildingUniqueId).Get() != Component
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| ApplyingPlayerRepairIds.Contains(BuildingUniqueId))
	{
		return false;
	}
	FCraftingRecipeConfig Recipe;
	if (!GetRecipeConfig(RecipeId, Component->CraftingGroup, Recipe))
	{
		return false;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	FCraftingBuildingData Original;
	FCraftingTransferJournal Pending;
	if (!SaveGame || SaveGame->GetPendingTransfer(BuildingUniqueId, Pending)
		|| !SaveGame->GetCraftingData(BuildingUniqueId, Original) || Original.Process.IsActive()
		|| Original.CraftingGroup != Component->CraftingGroup
		|| !HasRecipeMaterials(Original.ItemDatas, Recipe))
	{
		return false;
	}
	FCraftingBuildingData Updated = Original;
	const UBuildingManagerSubsystem* BuildingManager = GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>();
	const int64 Now = BuildingManager ? BuildingManager->GetNow() : FDateTime::UtcNow().ToUnixTimestamp();
	if (Recipe.DurationSeconds > MAX_int64 - Now)
	{
		return false;
	}
	Updated.Process.RecipeId = Recipe.Id;
	Updated.Process.StartUnixSeconds = Now;
	Updated.Process.FinishUnixSeconds = Now + Recipe.DurationSeconds;
	CommitCraftingData(Original, Updated);
	return true;
}

bool UCraftingSubsystem::Server_CancelCrafting(UCraftingComponent* Component, ARobotPlayerState* PlayerState)
{
	if (!bWorldSaveReady || !IsValid(Component) || !IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !Component->Server_IsWithinAccessRange(PlayerState->GetPawn()))
	{
		return false;
	}
	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	if (!UserId.IsValid() || !Server || !Server->IsPlayerReady(UserId)
		|| RegisteredComponents.FindRef(BuildingUniqueId).Get() != Component
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| ApplyingPlayerRepairIds.Contains(BuildingUniqueId))
	{
		return false;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	FCraftingBuildingData Original;
	FCraftingTransferJournal Pending;
	if (!SaveGame || SaveGame->GetPendingTransfer(BuildingUniqueId, Pending)
		|| !SaveGame->GetCraftingData(BuildingUniqueId, Original) || !Original.Process.IsActive())
	{
		return false;
	}
	FCraftingBuildingData Updated = Original;
	ResetProcess(Updated);
	CommitCraftingData(Original, Updated);
	return true;
}

void UCraftingSubsystem::CommitCraftingData(const FCraftingBuildingData& OriginalData,
	const FCraftingBuildingData& UpdatedData, const FRobotWriteSaveCallback& Callback)
{
	const FString BuildingUniqueId = OriginalData.BuildingUniqueId;
	if (BuildingUniqueId.IsEmpty() || BuildingUniqueId != UpdatedData.BuildingUniqueId
		|| CommittingCraftingIds.Contains(BuildingUniqueId))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	SaveGame->SetCraftingData(UpdatedData);
	CommittingCraftingIds.Add(BuildingUniqueId);
	if (UCraftingComponent* Component = RegisteredComponents.FindRef(BuildingUniqueId).Get())
	{
		Component->Server_Init(UpdatedData);
	}
	const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WorldSaveId, BuildingUniqueId, OriginalData, UpdatedData, Callback](const bool bSaved)
		{
			UCraftingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			Subsystem->CommittingCraftingIds.Remove(BuildingUniqueId);
			if (Subsystem->DiscardedCraftingIds.Contains(BuildingUniqueId))
			{
				Subsystem->DiscardedCraftingIds.Remove(BuildingUniqueId);
				if (Callback)
				{
					Callback(false);
				}
				return;
			}
			FCraftingBuildingData VisibleData = UpdatedData;
			if (!bSaved)
			{
				VisibleData = OriginalData;
				if (UCraftingSaveGame* CurrentSave = Subsystem->GetSaveGame<UCraftingSaveGame>(WorldSaveId))
				{
					CurrentSave->SetCraftingData(OriginalData);
				}
			}
			if (UCraftingComponent* Component = Subsystem->RegisteredComponents.FindRef(BuildingUniqueId).Get())
			{
				Component->Server_Init(VisibleData);
			}
			if (Callback)
			{
				Callback(bSaved);
			}
		});
}

void UCraftingSubsystem::CheckCompletedCrafting()
{
	if (!bWorldSaveReady)
	{
		return;
	}
	InitializeRegisteredComponents();
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		return;
	}
	const UBuildingManagerSubsystem* BuildingManager = GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>();
	const int64 Now = BuildingManager ? BuildingManager->GetNow() : FDateTime::UtcNow().ToUnixTimestamp();
	TArray<FString> ReadyIds;
	SaveGame->ForEachCraftingData([&ReadyIds, Now](const FString& BuildingUniqueId,
		const FCraftingBuildingData& Data)
	{
		if (Data.Process.IsActive() && Data.Process.FinishUnixSeconds <= Now)
		{
			ReadyIds.Add(BuildingUniqueId);
		}
	});
	for (const FString& BuildingUniqueId : ReadyIds)
	{
		CompleteCrafting(BuildingUniqueId);
	}
}

void UCraftingSubsystem::CompleteCrafting(const FString& BuildingUniqueId)
{
	if (CommittingCraftingIds.Contains(BuildingUniqueId))
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	FCraftingBuildingData Original;
	FCraftingTransferJournal Pending;
	if (!SaveGame || SaveGame->GetPendingTransfer(BuildingUniqueId, Pending)
		|| !SaveGame->GetCraftingData(BuildingUniqueId, Original) || !Original.Process.IsActive())
	{
		return;
	}
	if (Original.Process.ProcessType == RobotRepairTags::RepairType_CoreItem)
	{
		CompleteCoreRepair(Original);
		return;
	}
	if (Original.Process.ProcessType == RobotRepairTags::RepairType_PlayerAttribute)
	{
		CompletePlayerAttributeRepair(Original);
		return;
	}
	FCraftingBuildingData Updated = Original;
	// 配置资产可能仍在异步加载；此时保持到期状态等待下一次定时检查，不能误取消合成。
	if (!GetCraftingConfigDataAsset())
	{
		return;
	}
	FCraftingRecipeConfig Recipe;
	if (!GetRecipeConfig(Original.Process.RecipeId, Original.CraftingGroup, Recipe)
		|| !ApplyRecipe(Updated.ItemDatas, Updated.InventorySize, Recipe))
	{
		// 材料在合成期间可被任何人取回；到期时不足或没有产物空间则自动终止，不扣材料。
		ResetProcess(Updated);
		CommitCraftingData(Original, Updated);
		return;
	}
	ResetProcess(Updated);
	CommitCraftingData(Original, Updated);
}

bool UCraftingSubsystem::HasProcessMaterials(const TArray<FItemData>& Items,
	const TArray<FCraftingProcessMaterial>& Materials)
{
	for (const FCraftingProcessMaterial& Material : Materials)
	{
		if (!Material.IsValid())
		{
			return false;
		}
		int64 Available = 0;
		for (const FItemData& Item : Items)
		{
			if (Item.ItemId.Equals(Material.ItemId, ESearchCase::CaseSensitive)
				&& Item.Value == Material.Value && Item.AttributeValues.IsEmpty() && Item.Count > 0)
			{
				Available = Item.Count > MAX_int64 - Available ? MAX_int64 : Available + Item.Count;
			}
		}
		if (Available < Material.Count)
		{
			return false;
		}
	}
	return !Materials.IsEmpty();
}

bool UCraftingSubsystem::ApplyProcessMaterials(TArray<FItemData>& Items,
	const TArray<FCraftingProcessMaterial>& Materials)
{
	if (!HasProcessMaterials(Items, Materials))
	{
		return false;
	}
	TArray<FItemData> Updated = Items;
	for (const FCraftingProcessMaterial& Material : Materials)
	{
		int64 Remaining = Material.Count;
		for (int32 ItemIndex = Updated.Num() - 1; ItemIndex >= 0 && Remaining > 0; --ItemIndex)
		{
			FItemData& Item = Updated[ItemIndex];
			if (!Item.ItemId.Equals(Material.ItemId, ESearchCase::CaseSensitive)
				|| Item.Value != Material.Value || !Item.AttributeValues.IsEmpty() || Item.Count <= 0)
			{
				continue;
			}
			const int64 Consumed = FMath::Min(Item.Count, Remaining);
			Item.Count -= Consumed;
			Remaining -= Consumed;
			if (Item.Count == 0)
			{
				Updated.RemoveAt(ItemIndex);
			}
		}
		if (Remaining != 0)
		{
			return false;
		}
	}
	Items = MoveTemp(Updated);
	return true;
}

bool UCraftingSubsystem::ApplyCoreRepairResult(TArray<FItemData>& Items, const int32 InventorySize,
	const FCraftingProcessData& Process) const
{
	if (Process.ProcessType != RobotRepairTags::RepairType_CoreItem || Process.TargetSlot < 0
		|| Process.TargetSlot >= InventorySize || Process.SourceItem.Count != 1
		|| Process.ResultItem.Count != 1 || Process.SourceItem.Slot != Process.TargetSlot
		|| Process.ResultItem.Slot != Process.TargetSlot
		|| !Process.SourceItem.ItemId.Equals(Process.ResultItem.ItemId, ESearchCase::CaseSensitive))
	{
		return false;
	}
	const FItemData* Source = Items.FindByPredicate([&Process](const FItemData& Item)
	{
		return Item.Slot == Process.TargetSlot;
	});
	if (!Source || !AreItemSnapshotsEqual(*Source, Process.SourceItem))
	{
		return false;
	}
	TArray<FItemData> Updated = Items;
	if (!ApplyProcessMaterials(Updated, Process.Materials))
	{
		return false;
	}
	FItemData* UpdatedSource = Updated.FindByPredicate([&Process](const FItemData& Item)
	{
		return Item.Slot == Process.TargetSlot;
	});
	if (!UpdatedSource || !AreItemSnapshotsEqual(*UpdatedSource, Process.SourceItem))
	{
		return false;
	}
	*UpdatedSource = Process.ResultItem;
	UpdatedSource->Slot = Process.TargetSlot;
	Items = MoveTemp(Updated);
	return true;
}

void UCraftingSubsystem::CompleteCoreRepair(const FCraftingBuildingData& OriginalData)
{
	FCraftingBuildingData Updated = OriginalData;
	if (!ApplyCoreRepairResult(Updated.ItemDatas, Updated.InventorySize, Updated.Process))
	{
		// 维修输入在计时期间被锁定；若旧存档异常则保留任务，避免无故吞掉核心或材料。
		return;
	}
	ResetProcess(Updated);
	CommitCraftingData(OriginalData, Updated);
}

void UCraftingSubsystem::CompletePlayerAttributeRepair(const FCraftingBuildingData& OriginalData)
{
	const FString BuildingUniqueId = OriginalData.BuildingUniqueId;
	const FCraftingProcessData& Process = OriginalData.Process;
	if (ApplyingPlayerRepairIds.Contains(BuildingUniqueId)
		|| Process.ProcessType != RobotRepairTags::RepairType_PlayerAttribute
		|| !Process.InitiatorUserId.IsValid() || Process.TransactionId.IsEmpty()
		|| !Process.TargetAttribute.IsValid() || !FMath::IsFinite(Process.RestoreAmount)
		|| Process.RestoreAmount <= 0.0f || !HasProcessMaterials(OriginalData.ItemDatas, Process.Materials))
	{
		return;
	}
	UPlayerDataSubsystem* PlayerData = GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>();
	if (!PlayerData)
	{
		return;
	}
	ApplyingPlayerRepairIds.Add(BuildingUniqueId);
	const FUniqueNetIdRepl UserId = Process.InitiatorUserId;
	const FString TransactionId = Process.TransactionId;
	const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
	PlayerData->Server_ApplyBuildingAttributeRepair(UserId, TransactionId, Process.TargetAttribute,
		Process.RestoreAmount,
		[WeakThis, BuildingUniqueId, UserId, TransactionId](const bool bPlayerSaved)
		{
			UCraftingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			if (!bPlayerSaved)
			{
				Subsystem->ApplyingPlayerRepairIds.Remove(BuildingUniqueId);
				Subsystem->PersistedRemovedCraftingIds.Remove(BuildingUniqueId);
				Subsystem->DiscardedCraftingIds.Remove(BuildingUniqueId);
				return;
			}
			const FUniqueNetIdRepl WorldSaveId;
			UCraftingSaveGame* SaveGame = Subsystem->GetSaveGame<UCraftingSaveGame>(WorldSaveId);
			FCraftingBuildingData Current;
			if (!SaveGame || !SaveGame->GetCraftingData(BuildingUniqueId, Current))
			{
				// 建筑可能在结算期间被攻击摧毁；必须等容器删除真正落盘后才能清回执。
				Subsystem->TryFinalizeDiscardedPlayerRepair(BuildingUniqueId, UserId, TransactionId);
				return;
			}
			if (!Current.Process.IsActive() || Current.Process.TransactionId != TransactionId
				|| Current.Process.ProcessType != RobotRepairTags::RepairType_PlayerAttribute)
			{
				Subsystem->ApplyingPlayerRepairIds.Remove(BuildingUniqueId);
				return;
			}
			FCraftingBuildingData Updated = Current;
			if (!ApplyProcessMaterials(Updated.ItemDatas, Updated.Process.Materials))
			{
				Subsystem->ApplyingPlayerRepairIds.Remove(BuildingUniqueId);
				return;
			}
			ResetProcess(Updated);
			Subsystem->CommitCraftingData(Current, Updated,
				[WeakThis, BuildingUniqueId, UserId, TransactionId](const bool bBuildingSaved)
				{
					UCraftingSubsystem* CurrentSubsystem = WeakThis.Get();
					if (!CurrentSubsystem)
					{
						return;
					}
					CurrentSubsystem->ApplyingPlayerRepairIds.Remove(BuildingUniqueId);
					if (bBuildingSaved)
					{
						if (UPlayerDataSubsystem* CurrentPlayerData = CurrentSubsystem->GetGameInstance()
							->GetSubsystem<UPlayerDataSubsystem>())
						{
							CurrentPlayerData->Server_FinalizeBuildingAttributeRepair(UserId, TransactionId);
						}
					}
				});
		});
}

bool UCraftingSubsystem::IsAllowedMaterial(const FName Group, const FString& ItemId, const int32 Value) const
{
	TArray<FCraftingRecipeConfig> Recipes;
	GetRecipesForGroup(Group, Recipes);
	for (const FCraftingRecipeConfig& Recipe : Recipes)
	{
		for (const FCraftingRecipeItem& Material : Recipe.Materials)
		{
			if (Material.ItemId.Equals(ItemId, ESearchCase::CaseSensitive) && Material.Value == Value)
			{
				return true;
			}
		}
	}
	return false;
}

bool UCraftingSubsystem::IsPlayerAttributeRepairTransactionPending(const FString& TransactionId) const
{
	FGuid ParsedTransaction;
	if (!bWorldSaveReady || !FGuid::Parse(TransactionId, ParsedTransaction))
	{
		return false;
	}
	const FUniqueNetIdRepl WorldSaveId;
	const UCraftingSaveGame* SaveGame = const_cast<UCraftingSubsystem*>(this)
		->GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	bool bFound = false;
	if (SaveGame)
	{
		SaveGame->ForEachCraftingData([&bFound, &TransactionId](const FString& BuildingUniqueId,
			const FCraftingBuildingData& Data)
		{
			if (!bFound && !BuildingUniqueId.IsEmpty()
				&& Data.Process.ProcessType == RobotRepairTags::RepairType_PlayerAttribute
				&& Data.Process.TransactionId == TransactionId)
			{
				bFound = true;
			}
		});
	}
	return bFound;
}

bool UCraftingSubsystem::Server_TakeItem(UCraftingComponent* Component, ARobotPlayerState* PlayerState,
	const int32 Slot, const int64 Count)
{
	if (!bWorldSaveReady || !IsValid(Component) || !IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !Component->Server_IsWithinAccessRange(PlayerState->GetPawn()) || Slot < 0 || Count <= 0)
	{
		return false;
	}
	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	const UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	if (!UserId.IsValid() || !Server || !Server->IsPlayerReady(UserId) || !InventorySubsystem || !SaveGame
		|| RegisteredComponents.FindRef(BuildingUniqueId).Get() != Component
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| ApplyingPlayerRepairIds.Contains(BuildingUniqueId))
	{
		return false;
	}
	FCraftingTransferJournal Existing;
	FCraftingBuildingData Data;
	if (SaveGame->GetPendingTransfer(BuildingUniqueId, Existing)
		|| !SaveGame->GetCraftingData(BuildingUniqueId, Data)
		|| Data.Process.ProcessType.IsValid())
	{
		return false;
	}
	const FItemData* SourceItem = Data.ItemDatas.FindByPredicate([Slot](const FItemData& Item)
	{
		return Item.Slot == Slot;
	});
	if (!SourceItem || SourceItem->ItemId.IsEmpty() || SourceItem->Count < Count)
	{
		return false;
	}
	UInventoryComponent* PlayerInventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	int64 ValidatedCount = 0;
	int32 TargetSlot = INDEX_NONE;
	if (!PlayerInventory || !PlayerInventory->Server_CheckSlotForItem(*SourceItem,
		Count, ValidatedCount, TargetSlot) || ValidatedCount != Count || TargetSlot < 0)
	{
		return false;
	}
	FCraftingTransferJournal Journal;
	Journal.TransferId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.BuildingUniqueId = BuildingUniqueId;
	Journal.SourceSlot = Slot;
	Journal.TargetSlot = TargetSlot;
	Journal.ItemId = SourceItem->ItemId;
	Journal.Count = Count;
	Journal.Value = SourceItem->Value;
	Journal.AttributeValues = SourceItem->AttributeValues;
	Journal.PlayerUserId = UserId;
	if (!SaveGame->BeginTransfer(Journal))
	{
		return false;
	}
	const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
	const TWeakObjectPtr<UCraftingComponent> WeakComponent(Component);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakComponent, WorldSaveId, Journal](const bool bJournalSaved)
		{
			UCraftingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UCraftingSaveGame* CurrentSave = Subsystem->GetSaveGame<UCraftingSaveGame>(WorldSaveId);
			FCraftingTransferJournal CurrentJournal;
			if (!bJournalSaved || !CurrentSave || !CurrentSave->GetPendingTransfer(
				Journal.BuildingUniqueId, CurrentJournal) || CurrentJournal.TransferId != Journal.TransferId)
			{
				if (CurrentSave)
				{
					CurrentSave->CancelPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId);
				}
				Subsystem->DiscardedCraftingIds.Remove(Journal.BuildingUniqueId);
				return;
			}
			UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			if (!Inventory)
			{
				CurrentSave->CancelPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId);
				Subsystem->Server_SaveSaveGame(WorldSaveId, CurrentSave, FRobotWriteSaveCallback());
				return;
			}
			FItemData Item;
			Item.Slot = Journal.TargetSlot;
			Item.ItemId = Journal.ItemId;
			Item.Count = Journal.Count;
			Item.Value = Journal.Value;
			Item.AttributeValues = Journal.AttributeValues;
			Inventory->ApplyStorageTransfer(Journal.PlayerUserId, Journal.TransferId, Journal.TargetSlot, Item,
				[WeakThis, WeakComponent, WorldSaveId, Journal, Item](const bool bInventorySaved)
				{
					UCraftingSubsystem* Inner = WeakThis.Get();
					if (!Inner)
					{
						return;
					}
					if (bInventorySaved)
					{
						Inner->FinishTransfer(WeakComponent.Get(), Journal);
						return;
					}
					UInventorySubsystem* CurrentInventory = Inner->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
					const bool bRolledBack = CurrentInventory && (!CurrentInventory->HasAppliedStorageTransfer(
						Journal.PlayerUserId, Journal.TransferId) || CurrentInventory->RollbackStorageTransfer(
							Journal.PlayerUserId, Journal.TransferId, Journal.TargetSlot, Item));
					if (!bRolledBack)
					{
						return;
					}
					if (UCraftingSaveGame* Source = Inner->GetSaveGame<UCraftingSaveGame>(WorldSaveId))
					{
						if (Source->CancelPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId))
						{
							Inner->Server_SaveSaveGame(WorldSaveId, Source, FRobotWriteSaveCallback());
						}
					}
					Inner->DiscardedCraftingIds.Remove(Journal.BuildingUniqueId);
				});
		});
	return true;
}

bool UCraftingSubsystem::Server_PutItem(UCraftingComponent* Component, ARobotPlayerState* PlayerState,
	const int32 InventorySlot, const int32 CraftingSlot, const int64 Count)
{
	if (!bWorldSaveReady || !IsValid(Component) || !IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !Component->Server_IsWithinAccessRange(PlayerState->GetPawn()) || InventorySlot < 0
		|| CraftingSlot < 0 || Count <= 0)
	{
		return false;
	}
	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	const FString BuildingUniqueId = Component->GetBuildingUniqueId();
	const UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!UserId.IsValid() || !Server || !Server->IsPlayerReady(UserId) || !InventorySubsystem || !SaveGame
		|| RegisteredComponents.FindRef(BuildingUniqueId).Get() != Component
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| ApplyingPlayerRepairIds.Contains(BuildingUniqueId))
	{
		return false;
	}
	FCraftingTransferJournal Existing;
	FCraftingBuildingData Data;
	if (SaveGame->GetPendingTransfer(BuildingUniqueId, Existing)
		|| !SaveGame->GetCraftingData(BuildingUniqueId, Data)
		|| Data.Process.ProcessType.IsValid())
	{
		return false;
	}
	UInventoryComponent* PlayerInventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	TArray<FItemData> PlayerItems;
	if (!PlayerInventory)
	{
		return false;
	}
	PlayerInventory->Server_GetItems(PlayerItems);
	const FItemData* SourceItem = PlayerItems.FindByPredicate([InventorySlot](const FItemData& Item)
	{
		return Item.Slot == InventorySlot;
	});
	int64 ValidatedCount = 0;
	int32 ValidatedSlot = INDEX_NONE;
	if (!SourceItem || SourceItem->Count < Count
		|| !IsInputItemAllowed(Component, *SourceItem)
		|| !Component->Server_CheckSlotForItem(*SourceItem, Count,
			ValidatedCount, ValidatedSlot, CraftingSlot)
		|| ValidatedCount != Count || ValidatedSlot != CraftingSlot)
	{
		return false;
	}
	FCraftingTransferJournal Journal;
	Journal.TransferId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.BuildingUniqueId = BuildingUniqueId;
	Journal.SourceSlot = InventorySlot;
	Journal.TargetSlot = CraftingSlot;
	Journal.ItemId = SourceItem->ItemId;
	Journal.Count = Count;
	Journal.Value = SourceItem->Value;
	Journal.AttributeValues = SourceItem->AttributeValues;
	Journal.PlayerUserId = UserId;
	Journal.bDeposit = true;
	if (!SaveGame->BeginTransfer(Journal))
	{
		return false;
	}
	const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
	const TWeakObjectPtr<UCraftingComponent> WeakComponent(Component);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakComponent, WorldSaveId, Journal](const bool bJournalSaved)
		{
			UCraftingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UCraftingSaveGame* CurrentSave = Subsystem->GetSaveGame<UCraftingSaveGame>(WorldSaveId);
			FCraftingTransferJournal CurrentJournal;
			if (!bJournalSaved || !CurrentSave || !CurrentSave->GetPendingTransfer(
				Journal.BuildingUniqueId, CurrentJournal) || CurrentJournal.TransferId != Journal.TransferId)
			{
				if (CurrentSave)
				{
					CurrentSave->CancelPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId);
				}
				Subsystem->DiscardedCraftingIds.Remove(Journal.BuildingUniqueId);
				return;
			}
			UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
			if (!Inventory)
			{
				CurrentSave->CancelPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId);
				Subsystem->Server_SaveSaveGame(WorldSaveId, CurrentSave, FRobotWriteSaveCallback());
				return;
			}
			FItemData ItemChange;
			ItemChange.Slot = Journal.SourceSlot;
			ItemChange.ItemId = Journal.ItemId;
			ItemChange.Count = -Journal.Count;
			ItemChange.Value = Journal.Value;
			ItemChange.AttributeValues = Journal.AttributeValues;
			Inventory->ApplyInventoryTransaction(Journal.PlayerUserId, Journal.TransferId, Journal.SourceSlot,
				ItemChange,
				[WeakThis, WeakComponent, WorldSaveId, Journal](const bool bInventorySaved)
				{
					UCraftingSubsystem* Inner = WeakThis.Get();
					if (!Inner)
					{
						return;
					}
					if (bInventorySaved)
					{
						Inner->FinishTransfer(WeakComponent.Get(), Journal);
						return;
					}
					if (UCraftingSaveGame* Source = Inner->GetSaveGame<UCraftingSaveGame>(WorldSaveId))
					{
						if (Source->CancelPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId))
						{
							Inner->Server_SaveSaveGame(WorldSaveId, Source, FRobotWriteSaveCallback());
						}
					}
					Inner->DiscardedCraftingIds.Remove(Journal.BuildingUniqueId);
				}, true);
		});
	return true;
}

void UCraftingSubsystem::FinishTransfer(UCraftingComponent* Component, const FCraftingTransferJournal& Journal)
{
	if (CommittingCraftingIds.Contains(Journal.BuildingUniqueId))
	{
		return;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	FCraftingBuildingData Original;
	FCraftingBuildingData Updated;
	if (!SaveGame || !SaveGame->GetCraftingData(Journal.BuildingUniqueId, Original))
	{
		if (DiscardedCraftingIds.Contains(Journal.BuildingUniqueId))
		{
			if (UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>())
			{
				Inventory->FinalizeStorageTransfer(Journal.PlayerUserId, Journal.TransferId);
			}
			DiscardedCraftingIds.Remove(Journal.BuildingUniqueId);
		}
		return;
	}
	if (!SaveGame->CommitPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId, Updated))
	{
		return;
	}
	if (!Journal.bDeposit && Updated.Process.IsActive())
	{
		FCraftingRecipeConfig Recipe;
		if (!GetRecipeConfig(Updated.Process.RecipeId, Updated.CraftingGroup, Recipe)
			|| !HasRecipeMaterials(Updated.ItemDatas, Recipe))
		{
			ResetProcess(Updated);
			SaveGame->SetCraftingData(Updated);
		}
	}
	CommittingCraftingIds.Add(Journal.BuildingUniqueId);
	const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
	const TWeakObjectPtr<UCraftingComponent> WeakComponent(Component);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, WeakComponent, WorldSaveId, Original, Updated, Journal](const bool bSaved)
		{
			UCraftingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			Subsystem->CommittingCraftingIds.Remove(Journal.BuildingUniqueId);
			if (!bSaved)
			{
				if (Subsystem->DiscardedCraftingIds.Contains(Journal.BuildingUniqueId))
				{
					if (UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
					{
						Inventory->FinalizeStorageTransfer(Journal.PlayerUserId, Journal.TransferId);
					}
					Subsystem->DiscardedCraftingIds.Remove(Journal.BuildingUniqueId);
					return;
				}
				if (UCraftingSaveGame* CurrentSave = Subsystem->GetSaveGame<UCraftingSaveGame>(WorldSaveId))
				{
					CurrentSave->RestoreFailedCommit(Original, Journal);
				}
				return;
			}
			UCraftingComponent* CurrentComponent = WeakComponent.Get();
			if (!CurrentComponent)
			{
				CurrentComponent = Subsystem->RegisteredComponents.FindRef(Journal.BuildingUniqueId).Get();
			}
			if (IsValid(CurrentComponent) && !Subsystem->DiscardedCraftingIds.Contains(Journal.BuildingUniqueId))
			{
				CurrentComponent->Server_Init(Updated);
			}
			if (UInventorySubsystem* Inventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>())
			{
				Inventory->FinalizeStorageTransfer(Journal.PlayerUserId, Journal.TransferId);
			}
			Subsystem->DiscardedCraftingIds.Remove(Journal.BuildingUniqueId);
		});
}

void UCraftingSubsystem::RecoverPendingTransfers()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PendingTransferRecoveryTimer);
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	UInventorySubsystem* Inventory = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!SaveGame || !Inventory)
	{
		return;
	}
	for (const FCraftingTransferJournal& Journal : SaveGame->GetPendingTransfers())
	{
		if (!Journal.IsValid())
		{
			continue;
		}
		const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
		Inventory->Server_LoadSaveGame(Journal.PlayerUserId,
			[WeakThis, WorldSaveId, Journal](const bool bLoaded, const bool bSaveNotFound, UBaseSaveGame*)
			{
				UCraftingSubsystem* Subsystem = WeakThis.Get();
				if (!Subsystem)
				{
					return;
				}
				if (!bLoaded && !bSaveNotFound)
				{
					// 接收者存档只是暂时加载失败，不能据此判定物品未入包，保留源日志等待重试。
					UE_LOG(LogTemp, Warning,
						TEXT("合成容器转移恢复时接收者存档加载失败，保留日志等待重试。Building=%s Transfer=%s"),
						*Journal.BuildingUniqueId, *Journal.TransferId);
					Subsystem->SchedulePendingTransferRecovery();
					return;
				}
				UCraftingSaveGame* CurrentSave = Subsystem->GetSaveGame<UCraftingSaveGame>(WorldSaveId);
				FCraftingTransferJournal CurrentJournal;
				if (!CurrentSave || !CurrentSave->GetPendingTransfer(Journal.BuildingUniqueId, CurrentJournal)
					|| CurrentJournal.TransferId != Journal.TransferId)
				{
					return;
				}
				UInventorySubsystem* CurrentInventory = Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>();
				if (bLoaded && CurrentInventory
					&& CurrentInventory->HasAppliedStorageTransfer(Journal.PlayerUserId, Journal.TransferId))
				{
					Subsystem->FinishTransfer(Subsystem->RegisteredComponents.FindRef(Journal.BuildingUniqueId).Get(), Journal);
					return;
				}
				if (CurrentSave->CancelPendingTransfer(Journal.BuildingUniqueId, Journal.TransferId))
				{
					Subsystem->Server_SaveSaveGame(WorldSaveId, CurrentSave, FRobotWriteSaveCallback());
				}
			});
	}
}

void UCraftingSubsystem::SchedulePendingTransferRecovery()
{
	UWorld* World = GetWorld();
	if (!World || World->GetTimerManager().IsTimerActive(PendingTransferRecoveryTimer))
	{
		return;
	}
	World->GetTimerManager().SetTimer(PendingTransferRecoveryTimer, this,
		&UCraftingSubsystem::RecoverPendingTransfers, 1.0f, false);
}

bool UCraftingSubsystem::Server_CheckBuildingCraftingRemoval(const FString& BuildingUniqueId,
	bool& bOutContainsItems, bool& bOutBusy) const
{
	bOutContainsItems = false;
	bOutBusy = false;
	if (BuildingUniqueId.IsEmpty())
	{
		return false;
	}
	if (PendingCraftingInitializationIds.Contains(BuildingUniqueId)
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| ApplyingPlayerRepairIds.Contains(BuildingUniqueId))
	{
		bOutBusy = true;
		return false;
	}
	const FUniqueNetIdRepl WorldSaveId;
	const UCraftingSaveGame* SaveGame = const_cast<UCraftingSubsystem*>(this)->GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		bOutBusy = RegisteredComponents.Contains(BuildingUniqueId);
		return !bOutBusy;
	}
	FCraftingBuildingData Data;
	if (!SaveGame->GetCraftingData(BuildingUniqueId, Data))
	{
		return true;
	}
	FCraftingTransferJournal Pending;
	if (Data.Process.IsActive() || SaveGame->GetPendingTransfer(BuildingUniqueId, Pending))
	{
		bOutBusy = true;
		return false;
	}
	bOutContainsItems = !Data.ItemDatas.IsEmpty();
	return !bOutContainsItems;
}

bool UCraftingSubsystem::Server_RemoveBuildingCrafting(const FString& BuildingUniqueId, const bool bDiscardItems)
{
	bool bContainsItems = false;
	bool bBusy = false;
	if (!Server_CheckBuildingCraftingRemoval(BuildingUniqueId, bContainsItems, bBusy)
		&& !bDiscardItems && (bContainsItems || bBusy))
	{
		return false;
	}
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	if (!SaveGame)
	{
		return !bBusy;
	}
	FCraftingTransferJournal PendingTransfer;
	const bool bWaitForPlayerRepairReceipt = ApplyingPlayerRepairIds.Contains(BuildingUniqueId);
	const bool bHasInFlightOperation = PendingCraftingInitializationIds.Contains(BuildingUniqueId)
		|| CommittingCraftingIds.Contains(BuildingUniqueId)
		|| ApplyingPlayerRepairIds.Contains(BuildingUniqueId)
		|| SaveGame->GetPendingTransfer(BuildingUniqueId, PendingTransfer);
	FCraftingBuildingData Removed;
	if (!SaveGame->RemoveCraftingData(BuildingUniqueId, Removed))
	{
		return true;
	}
	if (bHasInFlightOperation)
	{
		DiscardedCraftingIds.Add(BuildingUniqueId);
	}
	RegisteredComponents.Remove(BuildingUniqueId);
	SaveRemovedCraftingDataWithRetry(BuildingUniqueId, bWaitForPlayerRepairReceipt);
	return true;
}

void UCraftingSubsystem::SaveRemovedCraftingDataWithRetry(const FString& BuildingUniqueId,
	const bool bWaitForPlayerRepairReceipt)
{
	const FUniqueNetIdRepl WorldSaveId;
	UCraftingSaveGame* SaveGame = GetSaveGame<UCraftingSaveGame>(WorldSaveId);
	if (!SaveGame || BuildingUniqueId.IsEmpty())
	{
		return;
	}
	const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
	Server_SaveSaveGame(WorldSaveId, SaveGame,
		[WeakThis, BuildingUniqueId, bWaitForPlayerRepairReceipt](const bool bSaved)
		{
			UCraftingSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			if (bSaved)
			{
				if (bWaitForPlayerRepairReceipt
					&& Subsystem->ApplyingPlayerRepairIds.Contains(BuildingUniqueId))
				{
					Subsystem->PersistedRemovedCraftingIds.Add(BuildingUniqueId);
				}
				else
				{
					Subsystem->DiscardedCraftingIds.Remove(BuildingUniqueId);
				}
				return;
			}
			UE_LOG(LogTemp, Error,
				TEXT("建筑合成数据删除落盘失败，将自动重试。BuildingUniqueId=%s"), *BuildingUniqueId);
			if (UWorld* World = Subsystem->GetWorld())
			{
				FTimerHandle RetryTimer;
				World->GetTimerManager().SetTimer(RetryTimer, FTimerDelegate::CreateLambda(
					[WeakThis, BuildingUniqueId, bWaitForPlayerRepairReceipt]()
					{
						if (UCraftingSubsystem* RetrySubsystem = WeakThis.Get())
						{
							RetrySubsystem->SaveRemovedCraftingDataWithRetry(
								BuildingUniqueId, bWaitForPlayerRepairReceipt);
						}
					}), 1.0f, false);
			}
		});
}

void UCraftingSubsystem::TryFinalizeDiscardedPlayerRepair(const FString& BuildingUniqueId,
	const FUniqueNetIdRepl& UserId, const FString& TransactionId)
{
	if (!ApplyingPlayerRepairIds.Contains(BuildingUniqueId))
	{
		return;
	}
	if (PersistedRemovedCraftingIds.Remove(BuildingUniqueId) > 0)
	{
		ApplyingPlayerRepairIds.Remove(BuildingUniqueId);
		DiscardedCraftingIds.Remove(BuildingUniqueId);
		if (UPlayerDataSubsystem* PlayerData = GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>())
		{
			PlayerData->Server_FinalizeBuildingAttributeRepair(UserId, TransactionId);
		}
		return;
	}
	if (!DiscardedCraftingIds.Contains(BuildingUniqueId))
	{
		ApplyingPlayerRepairIds.Remove(BuildingUniqueId);
		return;
	}
	if (UWorld* World = GetWorld())
	{
		const TWeakObjectPtr<UCraftingSubsystem> WeakThis(this);
		FTimerHandle RetryTimer;
		World->GetTimerManager().SetTimer(RetryTimer, FTimerDelegate::CreateLambda(
			[WeakThis, BuildingUniqueId, UserId, TransactionId]()
			{
				if (UCraftingSubsystem* Subsystem = WeakThis.Get())
				{
					Subsystem->TryFinalizeDiscardedPlayerRepair(
						BuildingUniqueId, UserId, TransactionId);
				}
			}), 0.25f, false);
	}
}

CONFIG_DATA_ASSET(UCraftingSubsystem, CraftingConfigDataAsset,
	UCraftingConfigDataAsset::GetCraftingConfigDataAssetName())
