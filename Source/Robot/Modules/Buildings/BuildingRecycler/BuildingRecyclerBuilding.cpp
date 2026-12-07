#include "BuildingRecyclerBuilding.h"

#include "Components/SceneComponent.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"
#include "Robot/Modules/Crafting/CraftingSubsystem.h"
#include "Robot/Modules/Items/BaseStorageComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"

const FName UBuildingRecyclerComponent::RecipeGroup(TEXT("BuildingFabrication"));

UBuildingRecyclerComponent::UBuildingRecyclerComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 1.0f;
	SetIsReplicatedByDefault(true);
}

void UBuildingRecyclerComponent::BeginPlay()
{
	Super::BeginPlay();
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		if (UBaseStorageComponent* Storage = GetStorage())
		{
			Storage->Server_SetStorageSlotCount(StorageSlotCount);
		}
	}
}

void UBuildingRecyclerComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, bRecycling);
	DOREPLIFETIME(ThisClass, RecycleStartUnixSeconds);
	DOREPLIFETIME(ThisClass, RecycleFinishUnixSeconds);
	DOREPLIFETIME(ThisClass, RecycleRandomSeed);
	DOREPLIFETIME(ThisClass, bOutputPending);
}

void UBuildingRecyclerComponent::TickComponent(const float DeltaTime, const ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (GetOwner() && GetOwner()->HasAuthority() && bRecycling && RecycleFinishUnixSeconds > 0 && GetNow() >= RecycleFinishUnixSeconds)
	{
		TryCompleteRecycling();
	}
}

UBaseStorageComponent* UBuildingRecyclerComponent::GetStorage() const
{
	return GetOwner() ? GetOwner()->GetComponentByClass<UBaseStorageComponent>() : nullptr;
}

int64 UBuildingRecyclerComponent::GetNow() const
{
	if (const UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr)
	{
		if (const UBuildingManagerSubsystem* Manager = GameInstance->GetSubsystem<UBuildingManagerSubsystem>())
		{
			return Manager->GetNow();
		}
	}
	return FDateTime::UtcNow().ToUnixTimestamp();
}

int64 UBuildingRecyclerComponent::GetRemainingRecycleSeconds() const
{
	return bRecycling ? FMath::Max<int64>(0, RecycleFinishUnixSeconds - GetNow()) : 0;
}

bool UBuildingRecyclerComponent::HasOutputItems(const TArray<FItemData>& Items) const
{
	const UBuildingManagerSubsystem* Manager = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	for (const FItemData& Item : Items)
	{
		if (Item.ItemId.IsEmpty() || Item.Count <= 0 || Item.Slot >= InputSlotCount
			|| !Manager || !Manager->IsBuildingItemConfigured(Item.ItemId))
		{
			return true;
		}
	}
	return false;
}

int64 UBuildingRecyclerComponent::GetInputCount(const TArray<FItemData>& Items) const
{
	int64 Result = 0;
	for (const FItemData& Item : Items)
	{
		if (Item.Slot >= 0 && Item.Slot < InputSlotCount && Item.Count > 0)
		{
			Result = Item.Count > MAX_int64 - Result ? MAX_int64 : Result + Item.Count;
		}
	}
	return Result;
}

bool UBuildingRecyclerComponent::BuildResult(const TArray<FItemData>& InputItems, const int32 Seed,
	TArray<FItemData>& OutItems) const
{
	const UBuildingManagerSubsystem* BuildingManager = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	const UCraftingSubsystem* Crafting = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	UInventorySubsystem* Inventory = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	if (!BuildingManager || !Crafting || !Inventory || InputItems.Num() > InputSlotCount)
	{
		return false;
	}
	OutItems.Reset();
	FRandomStream Random(Seed);
	for (const FItemData& Input : InputItems)
	{
		if (Input.Slot < 0 || Input.Slot >= InputSlotCount || Input.Count <= 0
			|| !BuildingManager->IsBuildingItemConfigured(Input.ItemId))
		{
			return false;
		}
		TArray<FCraftingRecipeConfig> Recipes;
		Crafting->GetRecipesForGroup(RecipeGroup, Recipes);
		const FCraftingRecipeConfig* Recipe = Recipes.FindByPredicate([&Input](const FCraftingRecipeConfig& Candidate)
		{
			return Candidate.Result.ItemId == Input.ItemId;
		});
		if (!Recipe)
		{
			return false;
		}
		for (int64 Unit = 0; Unit < Input.Count; ++Unit)
		{
			for (const FCraftingRecipeItem& Material : Recipe->Materials)
			{
				const float Probability = Random.FRandRange(
					FMath::Clamp(FMath::Min(ReturnProbabilityMin, ReturnProbabilityMax), 0.0f, 1.0f),
					FMath::Clamp(FMath::Max(ReturnProbabilityMin, ReturnProbabilityMax), 0.0f, 1.0f));
				if (Random.FRand() > Probability)
				{
					continue;
				}
				const float Ratio = Random.FRandRange(
					FMath::Clamp(FMath::Min(ReturnCountRatioMin, ReturnCountRatioMax), 0.0f, 1.0f),
					FMath::Clamp(FMath::Max(ReturnCountRatioMin, ReturnCountRatioMax), 0.0f, 1.0f));
				const int64 Count = FMath::Clamp<int64>(
					FMath::RoundToInt64(static_cast<double>(Material.Count) * Ratio), 1, Material.Count);
				if (Count <= 0)
				{
					continue;
				}
				int64 Remaining = Count;
				const int32 MaxStack = Inventory->GetItemMaxStack(Material.ItemId);
				for (FItemData& Existing : OutItems)
				{
					if (Remaining <= 0) break;
					if (Existing.ItemId == Material.ItemId && Existing.Value == Material.Value)
					{
						const int64 Capacity = MaxStack > 0 ? FMath::Max<int64>(0, MaxStack - Existing.Count) : Remaining;
						const int64 Added = FMath::Min(Remaining, Capacity);
						Existing.Count += Added;
						Remaining -= Added;
					}
				}
				while (Remaining > 0)
				{
					if (OutItems.Num() >= StorageSlotCount)
					{
						return false;
					}
					FItemData Result;
					Result.Slot = OutItems.Num();
					Result.ItemId = Material.ItemId;
					Result.Value = Material.Value;
					Result.Count = MaxStack > 0 ? FMath::Min<int64>(Remaining, MaxStack) : Remaining;
					OutItems.Add(Result);
					Remaining -= Result.Count;
				}
			}
		}
	}
	return true;
}

bool UBuildingRecyclerComponent::PersistState(const bool bActive, const int64 Start, const int64 Finish,
	const int32 Seed, const TArray<FItemData>* OverrideItems)
{
	UBaseStorageComponent* Storage = GetStorage();
	UPlayerStateSubsystem* PlayerState = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>() : nullptr;
	if (!Storage || !PlayerState) return false;
	const TArray<FItemData> CapturedItems = OverrideItems ? *OverrideItems : TArray<FItemData>();
	return PlayerState->Server_UpdateBuildingStorage(Storage,
		[this, bActive, Start, Finish, Seed, OverrideItems, CapturedItems](FStorageItemDatas& Data)
		{
			if (OverrideItems) Data.ItemDatas = CapturedItems;
			Data.bRecyclerActive = bActive;
			Data.RecyclerStartUnixSeconds = bActive ? Start : 0;
			Data.RecyclerFinishUnixSeconds = bActive ? Finish : 0;
			Data.RecyclerRandomSeed = bActive ? Seed : 0;
			Data.bRecyclerOutputPending = !bActive && !Data.ItemDatas.IsEmpty();
			return true;
		});
}

bool UBuildingRecyclerComponent::Server_StartRecycling(ARobotPlayerState* PlayerState)
{
	UBaseStorageComponent* Storage = GetStorage();
	if (!GetOwner() || !GetOwner()->HasAuthority() || !IsValid(PlayerState) || !PlayerState->HasAuthority() || !Storage
		|| !Storage->Server_IsWithinAccessRange(PlayerState->GetPawn()) || bRecycling || bOutputPending)
	{
		return false;
	}
	TArray<FItemData> Items;
	Storage->Server_GetItems(Items);
	if (Items.IsEmpty() || HasOutputItems(Items) || GetInputCount(Items) > InputSlotCount)
	{
		return false;
	}
	const int32 Seed = FMath::Rand();
	TArray<FItemData> ResultItems;
	if (!BuildResult(Items, Seed, ResultItems))
	{
		return false;
	}
	const int64 Duration = RecycleDurationSeconds;
	const int64 Now = GetNow();
	const int64 Finish = Duration > MAX_int64 - Now ? MAX_int64 : Now + Duration;
	return PersistState(true, Now, Finish, Seed);
}

void UBuildingRecyclerComponent::TryCompleteRecycling()
{
	if (!bRecycling) return;
	UBaseStorageComponent* Storage = GetStorage();
	if (!Storage) return;
	TArray<FItemData> Items;
	Storage->Server_GetItems(Items);
	TArray<FItemData> ResultItems;
	if (!BuildResult(Items, RecycleRandomSeed, ResultItems)) return;
	PersistState(false, 0, 0, 0, &ResultItems);
}

void UBuildingRecyclerComponent::OnStorageInitialized(const FStorageItemDatas& Data)
{
	const bool bWasRecycling = bRecycling;
	bRecycling = Data.bRecyclerActive;
	RecycleStartUnixSeconds = Data.RecyclerStartUnixSeconds;
	RecycleFinishUnixSeconds = Data.RecyclerFinishUnixSeconds;
	RecycleRandomSeed = Data.RecyclerRandomSeed;
	bOutputPending = Data.bRecyclerOutputPending;
	if (bWasRecycling != bRecycling) OnStateChanged.Broadcast(bRecycling);
}

void UBuildingRecyclerComponent::OnRep_Recycling()
{
	OnStateChanged.Broadcast(bRecycling);
}

void UBuildingRecyclerComponent::PrepareStorageDataAfterTransfer(FStorageItemDatas& Data) const
{
	if (!Data.bRecyclerActive && Data.bRecyclerOutputPending && Data.ItemDatas.IsEmpty())
	{
		Data.bRecyclerOutputPending = false;
	}
}

bool UBuildingRecyclerComponent::Client_CanStartRecycling() const
{
	return !bRecycling && !bOutputPending && GetStorage() && GetStorage()->Client_IsInitialized();
}

bool UBuildingRecyclerComponent::CanPutStorageItem(UBaseStorageComponent* Storage,
	ARobotPlayerState* Picker, const int32 InventorySlot, const int32 StorageSlot, const int64 Count) const
{
	if (bRecycling || bOutputPending || !Storage || !Picker || StorageSlot < 0 || StorageSlot >= InputSlotCount || Count <= 0) return false;
	UInventoryComponent* Inventory = Picker->GetComponentByClass<UInventoryComponent>();
	UBuildingManagerSubsystem* Manager = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	TArray<FItemData> PlayerItems;
	TArray<FItemData> StoredItems;
	if (!Inventory || !Manager) return false;
	Inventory->Server_GetItems(PlayerItems);
	Storage->Server_GetItems(StoredItems);
	const FItemData* Source = PlayerItems.FindByPredicate([InventorySlot](const FItemData& Item) { return Item.Slot == InventorySlot; });
	return !HasOutputItems(StoredItems) && Source && Source->Count >= Count && Manager->IsBuildingItemConfigured(Source->ItemId)
		&& GetInputCount(StoredItems) + Count <= InputSlotCount;
}

bool UBuildingRecyclerComponent::CanTakeStorageItem(UBaseStorageComponent* Storage,
	ARobotPlayerState* Picker, const int32 StorageSlot, const int64 Count) const
{
	return Storage && Picker && StorageSlot >= 0 && StorageSlot < StorageSlotCount && Count > 0
		&& !bRecycling;
}

ABuildingRecyclerBuilding::ABuildingRecyclerBuilding()
{
	RecyclerComponent = CreateDefaultSubobject<UBuildingRecyclerComponent>(TEXT("RecyclerComponent"));
	RecyclerComponent->SetIsReplicated(true);
	if (StorageComponent) StorageComponent->Server_SetStorageSlotCount(25);
}

void ABuildingRecyclerBuilding::SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId,
	const FString& InParentUniqueId, const EBuildingState InState, const int64 InBuildStartTime,
	const int64 InBuildTime, const float InMaxHealth, const float InCurrentHealth)
{
	Super::SetData(InBuildingConfig, InUniqueId, InParentUniqueId, InState, InBuildStartTime,
		InBuildTime, InMaxHealth, InCurrentHealth);
	if (RecyclerComponent) RecyclerComponent->Server_SetRecycleDuration(InBuildingConfig.RecycleTime);
	if (HasAuthority() && StorageComponent) StorageComponent->Server_SetStorageSlotCount(25);
}

void ABuildingRecyclerBuilding::OnStorageInitialized(const FStorageItemDatas& InData)
{
	if (RecyclerComponent) RecyclerComponent->OnStorageInitialized(InData);
}

bool ABuildingRecyclerBuilding::CanPutStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
	const int32 InventorySlot, const int32 StorageSlot, const int64 Count) const
{
	return RecyclerComponent && RecyclerComponent->CanPutStorageItem(Storage, Picker, InventorySlot, StorageSlot, Count);
}

bool ABuildingRecyclerBuilding::CanTakeStorageItem(UBaseStorageComponent* Storage, ARobotPlayerState* Picker,
	const int32 StorageSlot, const int64 Count) const
{
	return RecyclerComponent && RecyclerComponent->CanTakeStorageItem(Storage, Picker, StorageSlot, Count);
}

void ABuildingRecyclerBuilding::PrepareStorageDataAfterTransfer(FStorageItemDatas& Data,
	const FStorageTransferJournal& Journal) const
{
	if (RecyclerComponent) RecyclerComponent->PrepareStorageDataAfterTransfer(Data);
}
