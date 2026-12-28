// Fill out your copyright notice in the Description page of Project Settings.


#include "BaseBuilding.h"

#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "BuildingManagerSubsystem.h"
#include "Robot/Modules/Crafting/CraftingComponent.h"
#include "Robot/Modules/Crafting/CraftingSubsystem.h"


// Sets default values
ABaseBuilding::ABaseBuilding()
{
	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	SetCanBeDamaged(true);
}

// Called when the game starts or when spawned
void ABaseBuilding::BeginPlay()
{
	Super::BeginPlay();
	RefreshBuildingHealthState();
}

// Called every frame
void ABaseBuilding::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
}

void ABaseBuilding::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, UniqueId);
	DOREPLIFETIME(ThisClass, ParentUniqueId);
	DOREPLIFETIME(ThisClass, BuildingItemId);
	DOREPLIFETIME(ThisClass, BuildStartTime);
	DOREPLIFETIME(ThisClass, BuildTime);
	DOREPLIFETIME(ThisClass, BuildElapsedAtSync);
	DOREPLIFETIME(ThisClass, BuildSyncServerWorldTime);
	DOREPLIFETIME(ThisClass, BuildingState);
	DOREPLIFETIME(ThisClass, MaxHealth);
	DOREPLIFETIME(ThisClass, CurrentHealth);
	DOREPLIFETIME(ThisClass, BuildingRepairData);
	DOREPLIFETIME(ThisClass, ControlConsoleData);
}

void ABaseBuilding::SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId,
	const FString& InParentUniqueId, const EBuildingState InState, const int64 InBuildStartTime,
	const int64 InBuildTime, const float InMaxHealth, const float InCurrentHealth)
{
	BuildingConfig = InBuildingConfig;
	BuildingItemId = InBuildingConfig.Id;
	UniqueId = InUniqueId;
	ParentUniqueId = InParentUniqueId;
	BuildStartTime = InBuildStartTime;
	BuildTime = FMath::Max<int64>(0, InBuildTime);
	int64 AuthoritativeNow = FDateTime::UtcNow().ToUnixTimestamp();
	if (HasAuthority() && GetNetMode() != NM_Client)
	{
		if (const UGameInstance* GameInstance = GetGameInstance())
		{
			if (const UBuildingManagerSubsystem* Manager = GameInstance->GetSubsystem<UBuildingManagerSubsystem>())
			{
				AuthoritativeNow = Manager->GetNow();
			}
		}
	}
	BuildElapsedAtSync = BuildStartTime > 0
		? static_cast<double>(FMath::Max<int64>(0, AuthoritativeNow - BuildStartTime)) : 0.0;
	BuildSyncServerWorldTime = GetWorld() && GetWorld()->GetGameState()
		? GetWorld()->GetGameState()->GetServerWorldTimeSeconds() : 0.0;
	SetHealth(InCurrentHealth, InMaxHealth);
	SetBuildingState(InState);
	if (HasAuthority() && GetNetMode() != NM_Client)
	{
		// 建筑子功能在 BeginPlay 时尚未获得建筑唯一 ID；SetData 完成后重新注册并恢复共享状态。
		if (UCraftingComponent* Crafting = GetComponentByClass<UCraftingComponent>())
		{
			if (UCraftingSubsystem* CraftingSubsystem = GetGameInstance()->GetSubsystem<UCraftingSubsystem>())
			{
				CraftingSubsystem->RegisterCraftingComponent(Crafting);
			}
		}
		ForceNetUpdate();
	}
}

void ABaseBuilding::SetHealth(const float InCurrentHealth, const float InMaxHealth)
{
	const float OldHealth = CurrentHealth;
	const float OldMaxHealth = MaxHealth;
	MaxHealth = FMath::Max(1.0f, InMaxHealth);
	CurrentHealth = FMath::Clamp(InCurrentHealth, 0.0f, MaxHealth);
	RefreshBuildingHealthState();
	if (!FMath::IsNearlyEqual(OldHealth, CurrentHealth) || !FMath::IsNearlyEqual(OldMaxHealth, MaxHealth))
	{
		OnBuildingHealthChanged.Broadcast(CurrentHealth, MaxHealth);
		if (HasAuthority())
		{
			ForceNetUpdate();
		}
	}
}

void ABaseBuilding::OnRep_CurrentHealth()
{
	RefreshBuildingHealthState();
	OnBuildingHealthChanged.Broadcast(CurrentHealth, MaxHealth);
}

void ABaseBuilding::SetBuildingRepairData(const FBuildingRepairData& InRepairData)
{
	BuildingRepairData = InRepairData;
	OnBuildingRepairStateChanged.Broadcast(BuildingRepairData);
}

void ABaseBuilding::OnRep_BuildingRepairData()
{
	OnBuildingRepairStateChanged.Broadcast(BuildingRepairData);
}

void ABaseBuilding::OnRep_ControlConsoleData()
{
}

bool ABaseBuilding::CanPlaceBuilding(const UWorld* World, const FTransform& Transform,
	const ABaseBuilding* ParentBuilding, FString& OutReason) const
{
	OutReason.Reset();
	return World != nullptr && !Transform.ContainsNaN();
}

FControlConsoleBuildingData ABaseBuilding::GetInitialControlConsoleData() const
{
	return FControlConsoleBuildingData();
}

void ABaseBuilding::SetControlConsoleData(const FControlConsoleBuildingData& InData)
{
	ControlConsoleData = InData;
	if (HasAuthority())
	{
		ForceNetUpdate();
	}
}

bool ABaseBuilding::IsWithinRepairAccessRange(const APawn* Pawn) const
{
	return IsValid(Pawn) && BuildingState == EBuildingState::Complete
		&& FMath::IsFinite(RepairAccessDistance) && RepairAccessDistance >= 50.0f
		&& FVector::DistSquared(Pawn->GetActorLocation(), GetActorLocation())
		<= FMath::Square(FMath::Clamp(RepairAccessDistance, 50.0f, 1000.0f));
}

EBuildingHealthState ABaseBuilding::CalculateBuildingHealthState() const
{
	if (CurrentHealth <= 0.0f)
	{
		return EBuildingHealthState::Damaged;
	}
	if (CurrentHealth < MaxHealth)
	{
		return EBuildingHealthState::Broken;
	}
	return EBuildingHealthState::Normal;
}

void ABaseBuilding::RefreshBuildingHealthState(const bool bForceUpdate)
{
	const EBuildingHealthState NewState = CalculateBuildingHealthState();
	if (!bForceUpdate && bBuildingHealthStateInitialized && BuildingHealthState == NewState)
	{
		return;
	}

	BuildingHealthState = NewState;
	bBuildingHealthStateInitialized = true;
	OnBuildingHealthStateChanged.Broadcast(BuildingHealthState);
	BP_OnBuildingHealthStateChanged(BuildingHealthState);
}

float ABaseBuilding::TakeDamage(const float DamageAmount, const FDamageEvent& DamageEvent,
	AController* EventInstigator, AActor* DamageCauser)
{
	if (!HasAuthority() || !CanBeDamaged() || DamageAmount <= 0.0f || UniqueId.IsEmpty())
	{
		return 0.0f;
	}
	const float ModifiedDamage = ModifyIncomingDamage(DamageAmount, DamageCauser);
	if (!FMath::IsFinite(ModifiedDamage) || ModifiedDamage <= 0.0f)
	{
		return 0.0f;
	}
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UBuildingManagerSubsystem* Manager = GameInstance->GetSubsystem<UBuildingManagerSubsystem>())
		{
			const float AppliedDamage = Manager->ApplyBuildingDamage(UniqueId, ModifiedDamage);
			if (AppliedDamage <= 0.0f)
			{
				return 0.0f;
			}
			// 只在服务器权威数据确实接受伤害后广播引擎伤害事件，避免被事务锁拒绝时产生假事件。
			Super::TakeDamage(AppliedDamage, DamageEvent, EventInstigator, DamageCauser);
			return AppliedDamage;
		}
	}
	return 0.0f;
}

float ABaseBuilding::ModifyIncomingDamage_Implementation(const float RawDamage, AActor* DamageCauser) const
{
	return RawDamage;
}

void ABaseBuilding::BP_OnBuildingHealthStateChanged_Implementation(const EBuildingHealthState NewState)
{
}

void ABaseBuilding::SetBuildingState(const EBuildingState InState)
{
	if (BuildingState != InState)
	{
		BuildingState = InState;
		OnBuildingStateChanged.Broadcast(BuildingState);
		if (HasAuthority())
		{
			ForceNetUpdate();
		}
	}
}

void ABaseBuilding::OnRep_BuildingState()
{
	OnBuildingStateChanged.Broadcast(BuildingState);
}

bool ABaseBuilding::CanInteractWithBuilding() const
{
	if (BuildingState != EBuildingState::Complete || CurrentHealth <= 0.0f)
	{
		return false;
	}
	if (!HasAuthority() || UniqueId.IsEmpty())
	{
		return true;
	}
	const UGameInstance* GameInstance = GetGameInstance();
	const UBuildingManagerSubsystem* Manager = GameInstance
		? GameInstance->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	return Manager && !Manager->IsBuildingInteractionBlocked(UniqueId);
}

int64 ABaseBuilding::GetBuildElapsedTime() const
{
	if (BuildStartTime <= 0)
	{
		return 0;
	}
	if (GetWorld() && GetWorld()->GetGameState() && BuildSyncServerWorldTime > 0.0)
	{
		const double ServerNow = GetWorld()->GetGameState()->GetServerWorldTimeSeconds();
		return FMath::Max<int64>(0, FMath::FloorToInt64(BuildElapsedAtSync
			+ FMath::Max(0.0, ServerNow - BuildSyncServerWorldTime)));
	}
	return FMath::Max<int64>(0, FDateTime::UtcNow().ToUnixTimestamp() - BuildStartTime);
}

float ABaseBuilding::GetBuildProgress() const
{
	return BuildTime <= 0 ? 1.0f
		: FMath::Clamp(static_cast<float>(GetBuildElapsedTime()) / static_cast<float>(BuildTime), 0.0f, 1.0f);
}
