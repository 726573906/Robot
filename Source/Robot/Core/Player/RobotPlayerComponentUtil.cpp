#include "RobotPlayerComponentUtil.h"

#include "Components/ActorComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"

bool RobotPlayerComponentUtil::CanPerformGameplayActions(const UActorComponent* Component)
{
	const ARobotPlayerState* PlayerState = GetRobotPlayerState(Component);
	return PlayerState && PlayerState->CanPerformGameplayActions();
}

ARobotPlayerState* RobotPlayerComponentUtil::GetRobotPlayerState(const UActorComponent* Component)
{
	return Component ? Cast<ARobotPlayerState>(Component->GetOwner()) : nullptr;
}

UInventoryComponent* RobotPlayerComponentUtil::GetInventoryComponent(const UActorComponent* Component)
{
	const ARobotPlayerState* PlayerState = GetRobotPlayerState(Component);
	return PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
}

FUniqueNetIdRepl RobotPlayerComponentUtil::GetClientUserId(const UActorComponent* Component)
{
	const UWorld* World = Component ? Component->GetWorld() : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	const USaveGameSubsystem* SaveGameSubsystem = GameInstance
		? GameInstance->GetSubsystem<USaveGameSubsystem>() : nullptr;
	const ARobotPlayerState* PlayerState = GetRobotPlayerState(Component);
	const APlayerController* PlayerController = PlayerState ? PlayerState->GetPlayerController() : nullptr;
	return SaveGameSubsystem
		? SaveGameSubsystem->Client_GetPlatformUserId(PlayerController ? PlayerController->GetLocalPlayer() : nullptr)
		: FUniqueNetIdRepl();
}

FUniqueNetIdRepl RobotPlayerComponentUtil::GetServerUserId(const UActorComponent* Component,
	const bool bRequirePlayerReady)
{
	const ARobotPlayerState* PlayerState = GetRobotPlayerState(Component);
	if (!PlayerState || !PlayerState->HasAuthority())
	{
		return FUniqueNetIdRepl();
	}

	const FUniqueNetIdRepl UserId = PlayerState->GetUniqueId();
	if (!UserId.IsValid() || !bRequirePlayerReady)
	{
		return UserId;
	}

	const UWorld* World = Component ? Component->GetWorld() : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	const UServerSubsystem* ServerSubsystem = GameInstance
		? GameInstance->GetSubsystem<UServerSubsystem>() : nullptr;
	return ServerSubsystem && ServerSubsystem->IsPlayerReady(UserId) ? UserId : FUniqueNetIdRepl();
}

FString RobotPlayerComponentUtil::GetServerPlayerAccountId(const UActorComponent* Component,
	const bool bRequirePlayerReady)
{
	const ARobotPlayerState* PlayerState = GetRobotPlayerState(Component);
	if (!PlayerState || !PlayerState->HasAuthority())
	{
		return FString();
	}
	if (bRequirePlayerReady && !GetServerUserId(Component, true).IsValid())
	{
		return FString();
	}
	return PlayerState->GetPlayerAccountId();
}

void RobotPlayerComponentUtil::ServerAddItem(const UActorComponent* Component, const int32 Slot,
	const FString& ItemId, const int64 Count, const int32 NewValue)
{
	const AActor* Owner = Component ? Component->GetOwner() : nullptr;
	if (!Owner || !Owner->HasAuthority())
	{
		return;
	}

	UInventoryComponent* Inventory = GetInventoryComponent(Component);
	const FUniqueNetIdRepl UserId = GetServerUserId(Component);
	if (Inventory && UserId.IsValid())
	{
		Inventory->Server_AddItem(UserId, Slot, ItemId, Count, NewValue);
	}
}

void RobotPlayerComponentUtil::ServerRemoveItem(const UActorComponent* Component, const int32 Slot,
	const FString& ItemId, const int64 Count)
{
	const AActor* Owner = Component ? Component->GetOwner() : nullptr;
	if (!Owner || !Owner->HasAuthority())
	{
		return;
	}

	UInventoryComponent* Inventory = GetInventoryComponent(Component);
	const FUniqueNetIdRepl UserId = GetServerUserId(Component);
	if (Inventory && UserId.IsValid())
	{
		Inventory->Server_RemoveItem(UserId, Slot, ItemId, Count);
	}
}

bool RobotPlayerComponentUtil::ServerExchangeItems(const UActorComponent* Component,
	const FString& CostItemId, const int64 CostCount, const FString& RewardItemId,
	const int64 RewardCount, const int32 RewardValue)
{
	const AActor* Owner = Component ? Component->GetOwner() : nullptr;
	if (!Owner || !Owner->HasAuthority())
	{
		return false;
	}

	UInventoryComponent* Inventory = GetInventoryComponent(Component);
	const FUniqueNetIdRepl UserId = GetServerUserId(Component);
	return Inventory && UserId.IsValid()
		&& Inventory->Server_ExchangeItems(UserId, CostItemId, CostCount, RewardItemId, RewardCount, RewardValue);
}

bool RobotPlayerComponentUtil::ServerCheckSlot(const UActorComponent* Component, const FString& ItemId,
	const int64 ChangeCount, int64& OutChangeCount, int32& OutSlot, const int32 Slot)
{
	const AActor* Owner = Component ? Component->GetOwner() : nullptr;
	if (!Owner || !Owner->HasAuthority())
	{
		return false;
	}

	UInventoryComponent* Inventory = GetInventoryComponent(Component);
	return Inventory && Inventory->Server_CheckSlot(ItemId, ChangeCount, OutChangeCount, OutSlot, Slot);
}

int32 RobotPlayerComponentUtil::ServerGetTotalValue(const UActorComponent* Component, const FString& ItemId)
{
	const AActor* Owner = Component ? Component->GetOwner() : nullptr;
	const UWorld* World = Component ? Component->GetWorld() : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	if (!Owner || !Owner->HasAuthority() || !GameInstance)
	{
		return 0;
	}

	UInventorySubsystem* InventorySubsystem = GameInstance->GetSubsystem<UInventorySubsystem>();
	return InventorySubsystem ? InventorySubsystem->GetTotalValue(ItemId) : 0;
}
