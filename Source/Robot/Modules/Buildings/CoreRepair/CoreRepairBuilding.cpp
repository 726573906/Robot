#include "CoreRepairBuilding.h"

#include "Components/SceneComponent.h"
#include "Robot/Modules/Crafting/CraftingSubsystem.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"

UCoreRepairComponent::UCoreRepairComponent()
{
	CraftingGroup = TEXT("CoreRepair");
	CraftingInventorySize = 30;
}

bool UCoreRepairComponent::ValidateConfiguration(FString& OutError) const
{
	if (!Super::ValidateConfiguration(OutError))
	{
		return false;
	}
	if (BaseRepairSeconds < 0 || !FMath::IsFinite(SecondsPerRestoredPoint) || SecondsPerRestoredPoint < 0.0f || MaxRepairSeconds < 0)
	{
		OutError = TEXT("核心维修耗时配置不能为负数，且每点维修秒数必须是有限值。");
		return false;
	}
	const UMechanicalCoreSubsystem* MechanicalCore = GetWorld() && GetWorld()->GetGameInstance() ? GetWorld()->GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
	if (!MechanicalCore || !MechanicalCore->ValidateCoreConfiguration(OutError))
	{
		return false;
	}
	return true;
}

bool UCoreRepairComponent::Server_StartCoreRepair(ARobotPlayerState* PlayerState, const int32 CoreSlot)
{
	UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Server_StartCoreRepair(this, PlayerState, CoreSlot);
}

bool UCoreRepairComponent::Server_EquipCore(ARobotPlayerState* PlayerState,
	const FString& CoreItemId, const int32 PreferredSlot)
{
	if (!IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !PlayerState->CanPerformGameplayActions() || !Server_IsWithinAccessRange(PlayerState->GetPawn())
		|| CoreItemId.IsEmpty() || IsCrafting())
	{
		return false;
	}
	UMechanicalCoreSubsystem* MechanicalCore = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
	if (!MechanicalCore)
	{
		return false;
	}
	const TWeakObjectPtr<ARobotPlayerState> WeakPlayerState(PlayerState);
	return MechanicalCore->Server_EquipCore(PlayerState->GetUniqueId(), CoreItemId, PreferredSlot,
		[WeakPlayerState](const bool bSucceeded)
		{
			if (!bSucceeded)
			{
				if (ARobotPlayerState* State = WeakPlayerState.Get())
				{
					if (ARobotPlayerController* Controller = State->GetRobotPlayerController())
					{
						Controller->NotifyClientPrompt(TEXT("MechanicalCore.EquipFailed"),
							NSLOCTEXT("RobotPrompt", "MechanicalCoreStationEquipFailed",
								"维修台安装核心失败：背包、槽位或核心事务状态已变化。"));
					}
				}
			}
		});
}

bool UCoreRepairComponent::Server_UnequipCore(ARobotPlayerState* PlayerState, const int32 CoreSlot)
{
	if (!IsValid(PlayerState) || !PlayerState->HasAuthority()
		|| !PlayerState->CanPerformGameplayActions() || !Server_IsWithinAccessRange(PlayerState->GetPawn())
		|| CoreSlot < 0 || IsCrafting())
	{
		return false;
	}
	UMechanicalCoreSubsystem* MechanicalCore = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>() : nullptr;
	if (!MechanicalCore)
	{
		return false;
	}
	const TWeakObjectPtr<ARobotPlayerState> WeakPlayerState(PlayerState);
	return MechanicalCore->Server_UnequipCore(PlayerState->GetUniqueId(), CoreSlot,
		[WeakPlayerState](const bool bSucceeded)
		{
			if (!bSucceeded)
			{
				if (ARobotPlayerState* State = WeakPlayerState.Get())
				{
					if (ARobotPlayerController* Controller = State->GetRobotPlayerController())
					{
						Controller->NotifyClientPrompt(TEXT("MechanicalCore.UnequipFailed"),
							NSLOCTEXT("RobotPrompt", "MechanicalCoreStationUnequipFailed",
								"维修台卸载核心失败：槽位、背包或核心事务状态已变化。"));
					}
				}
			}
		});
}

bool UCoreRepairComponent::Client_CanStartCoreRepair(const int32 CoreSlot) const
{
	const UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Client_CanStartCoreRepair(this, CoreSlot);
}

bool UCoreRepairComponent::Client_CanOperateCore() const
{
	FString ConfigurationError;
	return Client_IsInitialized() && !IsCrafting()
		&& ValidateConfiguration(ConfigurationError);
}

ACoreRepairBuilding::ACoreRepairBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	RepairComponent = CreateDefaultSubobject<UCoreRepairComponent>(TEXT("CoreRepairComponent"));
	RepairComponent->SetIsReplicated(true);
}
