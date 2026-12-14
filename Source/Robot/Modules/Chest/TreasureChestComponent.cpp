// Fill out your copyright notice in the Description page of Project Settings.


#include "TreasureChestComponent.h"

#include "Robot/Modules/Buildings/BaseBuilding.h"

#include "TreasureChestSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Login/ServerSubsystem.h"


// Sets default values for this component's properties
UTreasureChestComponent::UTreasureChestComponent()
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);

	// ...
}


// Called when the game starts
void UTreasureChestComponent::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		if (!UniqueId.IsEmpty())
		{
			if (UTreasureChestSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>())
			{
				Subsystem->RegisterChest(this);
			}
		}
	}
}

void UTreasureChestComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority() && !UniqueId.IsEmpty() && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UTreasureChestSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>())
		{
			Subsystem->UnregisterChest(this);
		}
	}
	Super::EndPlay(EndPlayReason);
}

void UTreasureChestComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, UniqueId);
	// 世界宝箱没有玩家 Owner，所有客户端都需要看到其共享内容。
	RESET_REPLIFETIME_CONDITION(UInventoryComponent, ItemDatas, COND_None);
	DOREPLIFETIME(UTreasureChestComponent, bInit);
	DOREPLIFETIME(UTreasureChestComponent, bOpened);
}

void UTreasureChestComponent::Server_SetInitialData(const FTreasureChestData& ServiceItem)
{
	if (!HasAuthority() || ServiceItem.UniqueId.IsEmpty())
	{
		return;
	}
	UniqueId = ServiceItem.UniqueId;
	PendingInitialData = ServiceItem;
	bHasPendingInitialData = true;
	if (AActor* OwnerActor = GetOwner()) OwnerActor->ForceNetUpdate();
}

bool UTreasureChestComponent::Server_ConsumeInitialData(FTreasureChestData& OutData)
{
	if (!HasAuthority() || !bHasPendingInitialData || PendingInitialData.UniqueId != UniqueId)
	{
		return false;
	}
	OutData = PendingInitialData;
	PendingInitialData = FTreasureChestData();
	bHasPendingInitialData = false;
	return true;
}

void UTreasureChestComponent::ServerSaveGame(const FUniqueNetIdRepl& UserId)
{
	if (HasAuthority() && bInit && !UniqueId.IsEmpty())
	{
		TArray<FItemData> ServiceItems;
		Server_GetItems(ServiceItems);
		FTreasureChestData TreasureChestData;
		TreasureChestData.UniqueId = UniqueId;
		TreasureChestData.ItemDatas = ServiceItems;
		TreasureChestData.bDepleted = ServiceItems.IsEmpty();
		TreasureChestData.bOpened = bOpened;
		UTreasureChestSubsystem* TreasureChestSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>();
		if (TreasureChestSubsystem)
		{
			TreasureChestSubsystem->SetChestData(TreasureChestData);
		}
	}
}

void UTreasureChestComponent::Server_Init(const FTreasureChestData& ServiceItem)
{
	if (HasAuthority() && !UniqueId.IsEmpty() && ServiceItem.UniqueId == UniqueId)
	{
		bHasPendingInitialData = false;
		bInit = true;
		bOpened = ServiceItem.bOpened;
		Server_InitItem(ServiceItem.ItemDatas);
		if (AActor* OwnerActor = GetOwner())
		{
			OwnerActor->ForceNetUpdate();
		}
	}
}

bool UTreasureChestComponent::Server_Open(ARobotPlayerState* Picker)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker)
		|| !Server_IsWithinAccessRange(Picker->GetPawn()))
	{
		return false;
	}
	if (UTreasureChestSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>())
	{
		return Subsystem->Server_OpenChest(this, Picker);
	}
	return false;
}

bool UTreasureChestComponent::Server_OpenForRewardRead(ARobotPlayerState* Picker,
	const TFunction<void(bool)>& Callback)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker)
		|| !Server_IsWithinAccessRange(Picker->GetPawn()))
	{
		return false;
	}
	if (UTreasureChestSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>())
	{
		return Subsystem->Server_OpenChest(this, Picker, Callback);
	}
	return false;
}

bool UTreasureChestComponent::Server_IsInitialized() const
{
	return HasAuthority() && bInit && !UniqueId.IsEmpty();
}

bool UTreasureChestComponent::Server_IsWithinAccessRange(const APawn* Pawn) const
{
	const AActor* OwnerActor = GetOwner();
	return Server_IsInitialized() && IsValid(Pawn) && IsValid(OwnerActor)
		&& (!OwnerActor->IsA<ABaseBuilding>() || CastChecked<ABaseBuilding>(OwnerActor)->CanInteractWithBuilding())
		&& FVector::DistSquared(Pawn->GetActorLocation(), OwnerActor->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UTreasureChestComponent::Client_IsWithinAccessRange(const APawn* Pawn) const
{
	const AActor* OwnerActor = GetOwner();
	return Client_IsInitialized() && IsValid(Pawn) && IsValid(OwnerActor)
		&& (!OwnerActor->IsA<ABaseBuilding>() || CastChecked<ABaseBuilding>(OwnerActor)->CanInteractWithBuilding())
		&& FVector::DistSquared(Pawn->GetActorLocation(), OwnerActor->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UTreasureChestComponent::Server_CheckOpenRequirements_Implementation(ARobotPlayerState* Picker,
	FText& OutFailureReason) const
{
	OutFailureReason = FText::GetEmpty();
	if (!IsValid(Picker))
	{
		return false;
	}
	FTreasureChestOpenItemRequirement Requirement;
	if (!Server_GetOpenItemRequirement(Picker, Requirement))
	{
		return true;
	}
	if (Requirement.ItemId.IsEmpty() || Requirement.Count <= 0)
	{
		OutFailureReason = FText::FromString(TEXT("宝箱开启条件配置无效"));
		return false;
	}
	const UInventoryComponent* Inventory = Picker->GetComponentByClass<UInventoryComponent>();
	if (!Inventory || Inventory->Server_GetItemCount(Requirement.ItemId) < Requirement.Count)
	{
		OutFailureReason = FText::FromString(TEXT("缺少宝箱开启所需道具"));
		return false;
	}
	return true;
}

bool UTreasureChestComponent::Server_GetOpenItemRequirement_Implementation(ARobotPlayerState* Picker,
	FTreasureChestOpenItemRequirement& OutRequirement) const
{
	return false;
}

bool UTreasureChestComponent::Server_TakeItem(ARobotPlayerState* Picker, const int32 Slot, const int64 Count)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker) || !Picker->HasAuthority()
		|| !Server_IsWithinAccessRange(Picker->GetPawn()) || Slot < 0 || Count <= 0)
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	const UServerSubsystem* ServerSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UServerSubsystem>();
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId))
	{
		return false;
	}
	if (UTreasureChestSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>())
	{
		return Subsystem->Server_TakeItem(this, Picker, Slot, Count);
	}
	return false;
}

bool UTreasureChestComponent::Server_TakeRewardItem(ARobotPlayerState* Picker, const int32 Slot, const int64 Count,
	const TFunction<void(bool)>& Callback)
{
	if (!HasAuthority() || !Server_IsInitialized() || !IsValid(Picker) || !Picker->HasAuthority()
		|| Slot < 0 || Count <= 0)
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	const UServerSubsystem* ServerSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UServerSubsystem>();
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId))
	{
		return false;
	}
	if (UTreasureChestSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>())
	{
		return Subsystem->Server_TakeItem(this, Picker, Slot, Count, false, true, Callback);
	}
	return false;
}

bool UTreasureChestComponent::Server_PutItem(ARobotPlayerState* Picker, const int32 InventorySlot,
	const int32 StorageSlot, const int64 Count)
{
	if (!bAllowDeposits || !HasAuthority() || !Server_IsInitialized() || !IsValid(Picker) || !Picker->HasAuthority()
		|| !Server_IsWithinAccessRange(Picker->GetPawn()) || InventorySlot < 0 || StorageSlot < 0 || Count <= 0)
	{
		return false;
	}
	const FUniqueNetIdRepl PickerUserId = Picker->GetUniqueId();
	const UServerSubsystem* ServerSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UServerSubsystem>();
	if (!PickerUserId.IsValid() || !ServerSubsystem || !ServerSubsystem->IsPlayerReady(PickerUserId))
	{
		return false;
	}
	if (UTreasureChestSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UTreasureChestSubsystem>())
	{
		return Subsystem->Server_PutItem(this, Picker, InventorySlot, StorageSlot, Count);
	}
	return false;
}
