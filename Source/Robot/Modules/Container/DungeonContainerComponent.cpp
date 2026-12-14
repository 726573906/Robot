#include "DungeonContainerComponent.h"

#include "DungeonContainerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/InventoryComponent.h"

void UDungeonContainerComponent::BeginPlay()
{
	// 跳过宝箱基类注册，副本容器由独立副本容器子系统管理。
	UInventoryComponent::BeginPlay();
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (HasAuthority() && GameInstance)
	{
		if (UDungeonContainerSubsystem* Subsystem = GameInstance->GetSubsystem<UDungeonContainerSubsystem>())
			Subsystem->RegisterContainer(this);
	}
}

void UDungeonContainerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (HasAuthority() && GameInstance)
	{
		if (UDungeonContainerSubsystem* Subsystem = GameInstance->GetSubsystem<UDungeonContainerSubsystem>())
			Subsystem->UnregisterContainer(this);
	}
	UActorComponent::EndPlay(EndPlayReason);
}

bool UDungeonContainerComponent::Server_Open(ARobotPlayerState* Picker)
{
	if (!HasAuthority() || !IsValid(Picker) || !Picker->HasAuthority()
		|| !Server_IsWithinAccessRange(Picker->GetPawn())) return false;
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (UDungeonContainerSubsystem* Subsystem = GameInstance
		? GameInstance->GetSubsystem<UDungeonContainerSubsystem>() : nullptr)
	{
		if (!Subsystem->Server_PrepareContainer(this)) return false;
	}
	return Super::Server_Open(Picker);
}

bool UDungeonContainerComponent::Server_OpenForRewardRead(ARobotPlayerState* Picker,
	const TFunction<void(bool)>& Callback)
{
	if (!HasAuthority() || !IsValid(Picker) || !Picker->HasAuthority()
		|| !Server_IsWithinAccessRange(Picker->GetPawn())) return false;
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (UDungeonContainerSubsystem* Subsystem = GameInstance
		? GameInstance->GetSubsystem<UDungeonContainerSubsystem>() : nullptr)
	{
		if (!Subsystem->Server_PrepareContainer(this)) return false;
	}
	return Super::Server_OpenForRewardRead(Picker, Callback);
}

bool UDungeonContainerComponent::Server_TakeItem(ARobotPlayerState* Picker, const int32 Slot, const int64 Count)
{
	if (!HasAuthority() || !IsValid(Picker) || !Picker->HasAuthority()
		|| !Server_IsWithinAccessRange(Picker->GetPawn())) return false;
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (UDungeonContainerSubsystem* Subsystem = GameInstance
		? GameInstance->GetSubsystem<UDungeonContainerSubsystem>() : nullptr)
	{
		if (!Subsystem->Server_PrepareContainer(this)) return false;
	}
	return Super::Server_TakeItem(Picker, Slot, Count);
}

bool UDungeonContainerComponent::Server_TakeRewardItem(ARobotPlayerState* Picker, const int32 Slot, const int64 Count,
	const TFunction<void(bool)>& Callback)
{
	if (!HasAuthority() || !IsValid(Picker) || !Picker->HasAuthority()) return false;
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (UDungeonContainerSubsystem* Subsystem = GameInstance
		? GameInstance->GetSubsystem<UDungeonContainerSubsystem>() : nullptr)
	{
		if (!Subsystem->Server_PrepareContainer(this)) return false;
	}
	return Super::Server_TakeRewardItem(Picker, Slot, Count, Callback);
}

bool UDungeonContainerComponent::Server_PutItem(ARobotPlayerState* Picker, const int32 InventorySlot,
	const int32 StorageSlot, const int64 Count)
{
	if (!HasAuthority() || !IsValid(Picker) || !Picker->HasAuthority()
		|| !Server_IsWithinAccessRange(Picker->GetPawn())) return false;
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	if (UDungeonContainerSubsystem* Subsystem = GameInstance
		? GameInstance->GetSubsystem<UDungeonContainerSubsystem>() : nullptr)
	{
		if (!Subsystem->Server_PrepareContainer(this)) return false;
	}
	return Super::Server_PutItem(Picker, InventorySlot, StorageSlot, Count);
}
