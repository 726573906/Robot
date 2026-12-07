// Fill out your copyright notice in the Description page of Project Settings.


#include "RPCActorComponent.h"

#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"

void URPCActorComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(URPCActorComponent, Server_Code, COND_OwnerOnly);
}

ARobotPlayerState* URPCActorComponent::GetRobotPlayerState() const
{
	return RobotPlayerComponentUtil::GetRobotPlayerState(this);
}

UInventoryComponent* URPCActorComponent::GetInventoryComponent() const
{
	return RobotPlayerComponentUtil::GetInventoryComponent(this);
}

void URPCActorComponent::Server_AddItemCommon(const int32 Slot, const FString& ItemId, int64 Count, const int32 NewValue)
{
	RobotPlayerComponentUtil::ServerAddItem(this, Slot, ItemId, Count, NewValue);
}

void URPCActorComponent::Server_RemoveItemCommon(const int32 Slot, const FString& ItemId, int64 Count)
{
	RobotPlayerComponentUtil::ServerRemoveItem(this, Slot, ItemId, Count);
}

bool URPCActorComponent::Server_ExchangeItemsCommon(const FString& CostItemId, const int64 CostCount,
	const FString& RewardItemId, const int64 RewardCount, const int32 RewardValue)
{
	return RobotPlayerComponentUtil::ServerExchangeItems(this, CostItemId, CostCount, RewardItemId,
		RewardCount, RewardValue);
}

bool URPCActorComponent::Server_CheckSlotCommon(const FString& ItemId, const int64 ChangeCount, int64& OutChangeCount, int32& OutSlot, const int32 Slot)
{
	return RobotPlayerComponentUtil::ServerCheckSlot(this, ItemId, ChangeCount, OutChangeCount, OutSlot, Slot);
}

int32 URPCActorComponent::Server_GetTotalValueCommon(const FString& ItemId)
{
	return RobotPlayerComponentUtil::ServerGetTotalValue(this, ItemId);
}

void URPCActorComponent::OnRep_ServerCode()
{
	UE_LOG(LogTemp, Log, TEXT("Server_Code: %s"), *Server_Code.ToString());
}

FUniqueNetIdRepl URPCActorComponent::Client_GetPlatformUserId() const
{
	return RobotPlayerComponentUtil::GetClientUserId(this);
}

FUniqueNetIdRepl URPCActorComponent::Server_GetOwningPlatformUserId() const
{
	return RobotPlayerComponentUtil::GetServerUserId(this);
}

FString URPCActorComponent::Server_GetOwningPlayerAccountId() const
{
	return RobotPlayerComponentUtil::GetServerPlayerAccountId(this);
}
