// Fill out your copyright notice in the Description page of Project Settings.


#include "BaseStorageComponent.h"

#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Items/Storage/StorageActor.h"

#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"

void UBaseStorageComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UBaseStorageComponent, ID, COND_None);
	DOREPLIFETIME_CONDITION(UBaseStorageComponent, Type, COND_None);
	DOREPLIFETIME_CONDITION(UBaseStorageComponent, bOpened, COND_None);
	DOREPLIFETIME_CONDITION(UBaseStorageComponent, bInitialized, COND_None);
	// ItemDatas 已由 UInventoryComponent 注册为 OwnerOnly；世界储物箱没有稳定的玩家 Owner，
	// 因此在派生类中重置继承属性的条件，而不是重复注册同一个复制属性。
	RESET_REPLIFETIME_CONDITION(UInventoryComponent, ItemDatas, COND_None);
}

// Sets default values for this component's properties
UBaseStorageComponent::UBaseStorageComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;

	// ...
}

// Called when the game starts
void UBaseStorageComponent::BeginPlay()
{
	Super::BeginPlay();

	// ...
}

// Called every frame
void UBaseStorageComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

void UBaseStorageComponent::ServerSaveGame(const FUniqueNetIdRepl& UserId)
{
	if (HasAuthority() && bServerInitialized)
	{
		UPlayerStateSubsystem* PlayerStateSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>();
		check(PlayerStateSubsystem);
		FStorageItemDatas StorageItemDatas;
		Server_GetStorageSnapshot(StorageItemDatas);
		PlayerStateSubsystem->SetItemDatas(StorageSaveId, StorageItemDatas);
	}
}

void UBaseStorageComponent::Server_SetStorageSlotCount(const int32 SlotCount)
{
	InventorySize = FMath::Clamp(SlotCount, 1, 1000);
	OnInventorySizeChanged.Broadcast(InventorySize);
}

void UBaseStorageComponent::Server_GetStorageSnapshot(FStorageItemDatas& OutData) const
{
	OutData = ServerDataSnapshot;
	TArray<FItemData> ServiceItems;
	const_cast<UBaseStorageComponent*>(this)->Server_GetItems(ServiceItems);
	OutData.ID = GetID();
	OutData.Type = GetType();
	OutData.BuildingUniqueId = StorageBuildingUniqueId;
	OutData.ItemDatas = MoveTemp(ServiceItems);
	OutData.Transform = GetOwner() ? GetOwner()->GetActorTransform() : FTransform::Identity;
	OutData.bOpened = bOpened;
}

void UBaseStorageComponent::Server_ApplyStorageSnapshot(const FStorageItemDatas& Data,
	const FUniqueNetIdRepl& SaveId)
{
	Server_Init(Data, SaveId);
}

void UBaseStorageComponent::Server_PrepareStorageDataAfterTransfer(FStorageItemDatas& Data,
	const FStorageTransferJournal& Journal) const
{
	if (const AStorageActor* StorageActor = Cast<AStorageActor>(GetOwner()))
	{
		StorageActor->PrepareStorageDataAfterTransfer(Data, Journal);
	}
}

void UBaseStorageComponent::Server_Init(FStorageItemDatas Items, const FUniqueNetIdRepl& SaveId)
{
	if (HasAuthority() && Items.ID >= 0)
	{
		Server_InitItem(Items.ItemDatas);
		ID = Items.ID;
		Type = Items.Type;
		bOpened = Items.bOpened;
		StorageSaveId = SaveId;
		StorageBuildingUniqueId = Items.BuildingUniqueId;
		ServerDataSnapshot = Items;
		bServerInitialized = true;
		bInitialized = true;
		if (AActor* OwnerActor = GetOwner())
		{
			OwnerActor->ForceNetUpdate();
			if (AStorageActor* StorageActor = Cast<AStorageActor>(OwnerActor))
			{
				StorageActor->OnStorageInitialized(Items);
			}
		}
	}
}

bool UBaseStorageComponent::Server_IsInitialized() const
{
	return HasAuthority() && bServerInitialized && ID >= 0;
}

bool UBaseStorageComponent::Server_IsWithinAccessRange(const APawn* Pawn) const
{
	const AActor* OwnerActor = GetOwner();
	return Server_IsInitialized() && IsValid(Pawn) && IsValid(OwnerActor)
		&& (!OwnerActor->IsA<ABaseBuilding>() || CastChecked<ABaseBuilding>(OwnerActor)->CanInteractWithBuilding())
		&& FVector::DistSquared(Pawn->GetActorLocation(), OwnerActor->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UBaseStorageComponent::Client_IsWithinAccessRange(const APawn* Pawn) const
{
	const AActor* OwnerActor = GetOwner();
	return Client_IsInitialized() && IsValid(Pawn) && IsValid(OwnerActor)
		&& (!OwnerActor->IsA<ABaseBuilding>() || CastChecked<ABaseBuilding>(OwnerActor)->CanInteractWithBuilding())
		&& FVector::DistSquared(Pawn->GetActorLocation(), OwnerActor->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

const FUniqueNetIdRepl& UBaseStorageComponent::Server_GetStorageSaveId() const
{
	return StorageSaveId;
}

bool UBaseStorageComponent::Server_TakeItem(ARobotPlayerState* Picker, const int32 Slot, const int64 Count)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker) || !Picker->HasAuthority()
		|| !Server_IsWithinAccessRange(Picker->GetPawn()) || Slot < 0 || Count <= 0)
	{
		return false;
	}
	if (AStorageActor* StorageActor = Cast<AStorageActor>(GetOwner()))
	{
		if (!StorageActor->CanTakeStorageItem(this, Picker, Slot, Count)) return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	if (!PickerUserId.IsValid())
	{
		return false;
	}
	if (UServerSubsystem* ServerSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		if (!ServerSubsystem->IsPlayerReady(PickerUserId))
		{
			return false;
		}
	}
	else
	{
		return false;
	}
	if (UPlayerStateSubsystem* PlayerStateSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
	{
		return PlayerStateSubsystem->Server_CommitStorageTake(this, Picker, Slot, Count);
	}
	return false;
}

bool UBaseStorageComponent::Server_TakeRewardItem(ARobotPlayerState* Picker, const int32 Slot, const int64 Count,
	const TFunction<void(bool)>& Callback)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker) || !Picker->HasAuthority()
		|| Slot < 0 || Count <= 0)
	{
		return false;
	}
	if (AStorageActor* StorageActor = Cast<AStorageActor>(GetOwner()))
	{
		if (!StorageActor->CanTakeStorageItem(this, Picker, Slot, Count)) return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	UServerSubsystem* ServerSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UServerSubsystem>();
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId))
	{
		return false;
	}
	if (UPlayerStateSubsystem* PlayerStateSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
	{
		return PlayerStateSubsystem->Server_CommitStorageTakeForRewardRead(this, Picker, Slot, Count, Callback);
	}
	return false;
}

bool UBaseStorageComponent::Server_Open(ARobotPlayerState* Picker)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker)
		|| !Server_IsWithinAccessRange(Picker->GetPawn()))
	{
		return false;
	}
	if (AStorageActor* StorageActor = Cast<AStorageActor>(GetOwner());
		StorageActor && StorageActor->HasCustomStorageOpen())
	{
		return StorageActor->Server_OpenStorage(this, Picker);
	}
	if (UPlayerStateSubsystem* PlayerStateSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
	{
		return PlayerStateSubsystem->Server_CommitStorageOpen(this, Picker);
	}
	return false;
}

bool UBaseStorageComponent::Server_OpenForRewardRead(ARobotPlayerState* Picker,
	const TFunction<void(bool)>& Callback)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker)
		|| !Server_IsWithinAccessRange(Picker->GetPawn()))
	{
		return false;
	}
	if (AStorageActor* StorageActor = Cast<AStorageActor>(GetOwner());
		StorageActor && StorageActor->HasCustomStorageOpen())
	{
		return StorageActor->Server_OpenStorage(this, Picker, Callback);
	}
	if (UPlayerStateSubsystem* PlayerStateSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
	{
		return PlayerStateSubsystem->Server_CommitStorageOpenWithCallback(this, Picker, Callback);
	}
	return false;
}

bool UBaseStorageComponent::Server_PutItem(ARobotPlayerState* Picker, const int32 InventorySlot,
	const int32 StorageSlot, const int64 Count)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker)
		|| !Server_IsWithinAccessRange(Picker->GetPawn()) || InventorySlot < 0 || StorageSlot < 0 || Count <= 0)
	{
		return false;
	}
	if (AStorageActor* StorageActor = Cast<AStorageActor>(GetOwner()))
	{
		if (!StorageActor->CanPutStorageItem(this, Picker, InventorySlot, StorageSlot, Count)) return false;
	}
	if (UPlayerStateSubsystem* PlayerStateSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
	{
		return PlayerStateSubsystem->Server_CommitStoragePut(this, Picker, InventorySlot, StorageSlot, Count);
	}
	return false;
}

int32 UBaseStorageComponent::GetID() const
{
	return ID;
}

int32 UBaseStorageComponent::GetType() const
{
	return Type;
}
