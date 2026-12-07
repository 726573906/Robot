#include "MiningBuilding.h"

#include "MiningSubsystem.h"
#include "Components/SceneComponent.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Modules/Buildings/BuildingManagerSubsystem.h"

bool UMiningBuildingComponent::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!FMath::IsFinite(MaxAccessDistance) || MaxAccessDistance < 50.0f || MaxAccessDistance > 1000.0f)
	{
		OutError = TEXT("矿机最大交互距离必须是 50 到 1000 之间的有限值。");
		return false;
	}
	if (MaxDurability <= 0)
	{
		OutError = TEXT("矿机最大耐久必须大于零。");
		return false;
	}
	if (MineralRules.IsEmpty())
	{
		OutError = TEXT("MineralRules 至少需要配置一种矿物。");
		return false;
	}
	for (const TPair<FName, FMineralExtractionRule>& Pair : MineralRules)
	{
		if (Pair.Key.IsNone() || !Pair.Value.IsValid() || Pair.Key != Pair.Value.MineralType)
		{
			OutError = FString::Printf(TEXT("矿物规则无效或 Map Key 与 MineralType 不一致：%s。"), *Pair.Key.ToString());
			return false;
		}
	}
	if (!DefaultMineralType.IsNone() && !FindRule(DefaultMineralType))
	{
		OutError = FString::Printf(TEXT("默认矿物类型不存在：%s。"), *DefaultMineralType.ToString());
		return false;
	}
	return true;
}

UMiningBuildingComponent::UMiningBuildingComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UMiningBuildingComponent::BeginPlay()
{
	Super::BeginPlay();
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		if (UMiningSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiningSubsystem>())
		{
			Subsystem->RegisterMiningComponent(this);
		}
	}
}

void UMiningBuildingComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetOwner() && GetOwner()->HasAuthority() && GetWorld() && GetWorld()->GetGameInstance())
	{
		if (UMiningSubsystem* Subsystem = GetWorld()->GetGameInstance()->GetSubsystem<UMiningSubsystem>())
		{
			Subsystem->UnregisterMiningComponent(this);
		}
	}
	Super::EndPlay(EndPlayReason);
}

void UMiningBuildingComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, MineralType);
	DOREPLIFETIME(ThisClass, LastUpdateUnixSeconds);
	DOREPLIFETIME(ThisClass, ProductionElapsedAtSync);
	DOREPLIFETIME(ThisClass, ProductionSyncServerWorldTime);
	DOREPLIFETIME(ThisClass, PendingOutputCount);
	DOREPLIFETIME(ThisClass, Durability);
}

const FMineralExtractionRule* UMiningBuildingComponent::FindRule(const FName InMineralType) const
{
	const FMineralExtractionRule* Rule = MineralRules.Find(InMineralType);
	return Rule && Rule->IsValid() && Rule->MineralType == InMineralType ? Rule : nullptr;
}

int64 UMiningBuildingComponent::GetEstimatedPendingOutput() const
{
	const FMineralExtractionRule* Rule = FindRule(MineralType);
	if (!Rule || Durability <= 0 || LastUpdateUnixSeconds <= 0)
	{
		return FMath::Max<int64>(0, PendingOutputCount);
	}
	double ElapsedSeconds = ProductionElapsedAtSync;
	if (GetWorld() && GetWorld()->GetGameState() && ProductionSyncServerWorldTime > 0.0)
	{
		ElapsedSeconds += FMath::Max(0.0, GetWorld()->GetGameState()->GetServerWorldTimeSeconds()
			- ProductionSyncServerWorldTime);
	}
	const int64 Elapsed = FMath::Max<int64>(0, FMath::FloorToInt64(ElapsedSeconds));
	const int64 Cycles = Elapsed / Rule->ProductionSeconds;
	const int64 Added = Cycles > MAX_int64 / Rule->AmountPerCycle
		? MAX_int64 : Cycles * Rule->AmountPerCycle;
	const int64 Estimated = Added > MAX_int64 - PendingOutputCount
		? MAX_int64 : PendingOutputCount + Added;
	const int64 DurabilityLimit = Durability / Rule->DurabilityCostPerItem;
	return FMath::Clamp<int64>(Estimated, 0, DurabilityLimit);
}

bool UMiningBuildingComponent::Client_IsWithinAccessRange(const APawn* Pawn) const
{
	const ABaseBuilding* Building = Cast<ABaseBuilding>(GetOwner());
	return IsValid(Pawn) && IsValid(Building) && Building->CanInteractWithBuilding()
		&& FVector::DistSquared(Pawn->GetActorLocation(), Building->GetActorLocation())
		<= FMath::Square(FMath::Max(50.0f, MaxAccessDistance));
}

bool UMiningBuildingComponent::Server_IsWithinAccessRange(const APawn* Pawn) const
{
	return GetOwner() && GetOwner()->HasAuthority() && Client_IsWithinAccessRange(Pawn);
}

void UMiningBuildingComponent::Server_ApplyState(const FMiningBuildingState& State)
{
	if (!GetOwner() || !GetOwner()->HasAuthority()) return;
	MineralType = State.MineralType;
	LastUpdateUnixSeconds = State.LastUpdateUnixSeconds;
	const UBuildingManagerSubsystem* Manager = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	const int64 ServerNow = Manager ? Manager->GetNow() : State.LastUpdateUnixSeconds;
	ProductionElapsedAtSync = static_cast<double>(FMath::Max<int64>(0,
		ServerNow - State.LastUpdateUnixSeconds));
	ProductionSyncServerWorldTime = GetWorld() && GetWorld()->GetGameState()
		? GetWorld()->GetGameState()->GetServerWorldTimeSeconds() : 0.0;
	PendingOutputCount = FMath::Max<int64>(0, State.PendingOutputCount);
	Durability = FMath::Max(0, State.Durability);
	GetOwner()->ForceNetUpdate();
}

AMiningBuilding::AMiningBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	MiningComponent = CreateDefaultSubobject<UMiningBuildingComponent>(TEXT("MiningComponent"));
	MiningComponent->SetIsReplicated(true);
}

void AMiningBuilding::SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId,
	const FString& InParentUniqueId, const EBuildingState InState, const int64 InBuildStartTime,
	const int64 InBuildTime, const float InMaxHealth, const float InCurrentHealth)
{
	Super::SetData(InBuildingConfig, InUniqueId, InParentUniqueId, InState, InBuildStartTime,
		InBuildTime, InMaxHealth, InCurrentHealth);
	if (HasAuthority() && MiningComponent)
	{
		if (UMiningSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UMiningSubsystem>())
		{
			Subsystem->RegisterMiningComponent(MiningComponent);
		}
	}
}

bool AMiningBuilding::CanDismantleBuilding() const
{
	const UMiningSubsystem* Subsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UMiningSubsystem>() : nullptr;
	return MiningComponent && Subsystem && Subsystem->CanDismantleMiningBuilding(MiningComponent);
}

void AMiningBuilding::HandleServerDismantled()
{
	if (HasAuthority() && GetGameInstance())
	{
		if (UMiningSubsystem* Subsystem = GetGameInstance()->GetSubsystem<UMiningSubsystem>())
		{
			Subsystem->Server_RemoveMiningState(GetUniqueId());
		}
	}
}
