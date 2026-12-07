#include "CraftingComponent.h"

#include "CraftingSubsystem.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"

UCraftingComponent::UCraftingComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UCraftingComponent::BeginPlay()
{
	InventorySize = FMath::Clamp(CraftingInventorySize, 1, 1000);
	Super::BeginPlay();
	if (HasAuthority() && GetNetMode() != NM_Client)
	{
		if (UCraftingSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>())
		{
			Subsystem->RegisterCraftingComponent(this);
		}
	}
}

void UCraftingComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (HasAuthority() && GetNetMode() != NM_Client && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UCraftingSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>())
		{
			Subsystem->UnregisterCraftingComponent(this);
		}
	}
	Super::EndPlay(EndPlayReason);
}

void UCraftingComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	RESET_REPLIFETIME_CONDITION(UInventoryComponent, ItemDatas, COND_None);
	DOREPLIFETIME(ThisClass, bInitialized);
	DOREPLIFETIME(ThisClass, ReplicatedProcess);
	DOREPLIFETIME(ThisClass, ProcessElapsedAtSync);
	DOREPLIFETIME(ThisClass, ProcessSyncServerWorldTime);
	DOREPLIFETIME(ThisClass, InventoryRevision);
}

void UCraftingComponent::ServerSaveGame(const FUniqueNetIdRepl& UserId)
{
	if (HasAuthority() && bInitialized)
	{
		if (UCraftingSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>())
		{
			Subsystem->Server_SaveComponentSnapshot(this);
		}
	}
}

FString UCraftingComponent::GetBuildingUniqueId() const
{
	const ABaseBuilding* Building = Cast<ABaseBuilding>(GetOwner());
	return Building ? Building->GetUniqueId() : FString();
}

bool UCraftingComponent::Server_IsInitialized() const
{
	return HasAuthority() && bInitialized && !GetBuildingUniqueId().IsEmpty();
}

bool UCraftingComponent::Server_IsWithinAccessRange(const APawn* Pawn) const
{
	const ABaseBuilding* Building = Cast<ABaseBuilding>(GetOwner());
	return Server_IsInitialized() && IsValid(Pawn) && IsValid(Building) && Building->CanInteractWithBuilding()
		&& FVector::DistSquared(Pawn->GetActorLocation(), Building->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UCraftingComponent::Client_IsWithinAccessRange(const APawn* Pawn) const
{
	const ABaseBuilding* Building = Cast<ABaseBuilding>(GetOwner());
	return bInitialized && IsValid(Pawn) && IsValid(Building) && Building->CanInteractWithBuilding()
		&& FVector::DistSquared(Pawn->GetActorLocation(), Building->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

void UCraftingComponent::Server_Init(const FCraftingBuildingData& Data)
{
	if (!HasAuthority() || Data.BuildingUniqueId.IsEmpty() || Data.BuildingUniqueId != GetBuildingUniqueId())
	{
		return;
	}
	const bool bWasActive = Process.IsActive();
	InventorySize = FMath::Clamp(FMath::Max(CraftingInventorySize, Data.InventorySize), 1, 1000);
	Server_InitItem(Data.ItemDatas);
	Process = Data.Process;
	ReplicatedProcess.SetFromServerProcess(Process);
	bInitialized = true;
	const UBuildingManagerSubsystem* BuildingManager = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	const int64 Now = BuildingManager ? BuildingManager->GetNow() : FDateTime::UtcNow().ToUnixTimestamp();
	ProcessElapsedAtSync = Process.IsActive()
		? static_cast<double>(FMath::Max<int64>(0, Now - Process.StartUnixSeconds)) : 0.0;
	ProcessSyncServerWorldTime = GetWorld() && GetWorld()->GetGameState()
		? GetWorld()->GetGameState()->GetServerWorldTimeSeconds() : 0.0;
	++InventoryRevision;
	OnCraftingInventoryChanged.Broadcast();
	if (bWasActive != Process.IsActive())
	{
		OnCraftingProcessChanged.Broadcast(Process.RecipeId, Process.IsActive());
	}
	if (AActor* OwnerActor = GetOwner())
	{
		OwnerActor->ForceNetUpdate();
	}
}

bool UCraftingComponent::Server_StartCrafting(ARobotPlayerState* PlayerState, const FString& RecipeId)
{
	UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Server_StartCrafting(this, PlayerState, RecipeId);
}

bool UCraftingComponent::Server_CancelCrafting(ARobotPlayerState* PlayerState)
{
	UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Server_CancelCrafting(this, PlayerState);
}

bool UCraftingComponent::Server_TakeItem(ARobotPlayerState* PlayerState, const int32 Slot, const int64 Count)
{
	UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Server_TakeItem(this, PlayerState, Slot, Count);
}

bool UCraftingComponent::Server_PutItem(ARobotPlayerState* PlayerState, const int32 InventorySlot,
	const int32 CraftingSlot, const int64 Count)
{
	UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Server_PutItem(this, PlayerState, InventorySlot, CraftingSlot, Count);
}

bool UCraftingComponent::Client_CanStartCrafting(const FString& RecipeId) const
{
	const UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return bInitialized && !ReplicatedProcess.IsActive() && Subsystem
		&& Subsystem->Client_CanStartCrafting(this, RecipeId);
}

bool UCraftingComponent::Client_IsInputItemAllowed(const FItemData& Item) const
{
	const UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->IsInputItemAllowed(this, Item);
}

void UCraftingComponent::GetAvailableRecipes(TArray<FCraftingRecipeConfig>& OutRecipes) const
{
	const UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	if (Subsystem)
	{
		Subsystem->GetRecipesForGroup(CraftingGroup, OutRecipes);
	}
	else
	{
		OutRecipes.Reset();
	}
}

bool UCraftingComponent::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (CraftingGroup.IsNone())
	{
		OutError = TEXT("CraftingGroup 不能为空。");
		return false;
	}
	if (CraftingInventorySize < 1 || CraftingInventorySize > 1000)
	{
		OutError = TEXT("共享容器容量必须位于 1 到 1000 之间。");
		return false;
	}
	if (!FMath::IsFinite(MaxAccessDistance) || MaxAccessDistance < 50.0f || MaxAccessDistance > 1000.0f)
	{
		OutError = TEXT("最大交互距离必须是 50 到 1000 之间的有限值。");
		return false;
	}
	return true;
}

int64 UCraftingComponent::GetCraftingElapsedSeconds() const
{
	if (!ReplicatedProcess.IsActive())
	{
		return 0;
	}
	double Elapsed = ProcessElapsedAtSync;
	if (GetWorld() && GetWorld()->GetGameState() && ProcessSyncServerWorldTime > 0.0)
	{
		Elapsed += FMath::Max(0.0, GetWorld()->GetGameState()->GetServerWorldTimeSeconds()
			- ProcessSyncServerWorldTime);
	}
	return FMath::Max<int64>(0, FMath::FloorToInt64(Elapsed));
}

int64 UCraftingComponent::GetCraftingRemainingSeconds() const
{
	if (!ReplicatedProcess.IsActive())
	{
		return 0;
	}
	const int64 Duration = FMath::Max<int64>(0,
		ReplicatedProcess.FinishUnixSeconds - ReplicatedProcess.StartUnixSeconds);
	return FMath::Max<int64>(0, Duration - GetCraftingElapsedSeconds());
}

void UCraftingComponent::OnRep_Process()
{
	OnCraftingProcessChanged.Broadcast(ReplicatedProcess.RecipeId, ReplicatedProcess.IsActive());
}

void UCraftingComponent::OnRep_InventoryRevision()
{
	OnCraftingInventoryChanged.Broadcast();
}
