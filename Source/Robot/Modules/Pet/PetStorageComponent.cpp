#include "PetStorageComponent.h"

#include "PetActor.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"

UPetStorageComponent::UPetStorageComponent()
{
	SetIsReplicatedByDefault(true);
	InventorySize = StorageSlotCount;
}

void UPetStorageComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UPetStorageComponent, OwnerPlayerAccountId);
}

bool UPetStorageComponent::Server_InitPetStorage(ARobotPlayerState* OwnerPlayerState,
	const int32 InCoreSlotIndex, const FString& InPetId)
{
	const FUniqueNetIdRepl InOwnerUserId = OwnerPlayerState ? OwnerPlayerState->GetUniqueId() : FUniqueNetIdRepl();
	if (!HasAuthority() || !OwnerPlayerState || !InOwnerUserId.IsValid() || InCoreSlotIndex < 0 || InPetId.IsEmpty())
	{
		return false;
	}
	OwnerUserId = InOwnerUserId;
	if (const APetActor* Pet = Cast<APetActor>(GetOwner()))
	{
		if (const ARobotPlayerState* PlayerState = Pet->GetPetOwnerPlayerState())
		{
			OwnerPlayerAccountId = PlayerState->GetPlayerAccountId();
		}
	}
	CoreSlotIndex = InCoreSlotIndex;
	PetId = InPetId;
	UPlayerStateSubsystem* PlayerStateSubsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>() : nullptr;
	return PlayerStateSubsystem
		&& PlayerStateSubsystem->Server_InitializePetStorage(this, OwnerPlayerState, InPetId);
}

bool UPetStorageComponent::Server_RebuildInventorySize()
{
	if (!HasAuthority()) return false;
	InventorySize = StorageSlotCount;
	OnInventorySizeChanged.Broadcast(InventorySize);
	return true;
}

