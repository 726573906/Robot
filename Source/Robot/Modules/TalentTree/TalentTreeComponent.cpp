// Fill out your copyright notice in the Description page of Project Settings.

#include "TalentTreeComponent.h"

#include "Net/UnrealNetwork.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Player/PlayerDataSubsystem.h"
#include "Robot/Modules/TalentTree/TalentTreeSubsystem.h"
#include "Robot/Modules/TalentTree/Tags/TalentFunctionTags.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"

namespace
{
	ARobotPlayerState* GetTalentPlayerState(const URobotTalentTreeComponent* Component)
	{
		return Component ? Cast<ARobotPlayerState>(Component->GetOwner()) : nullptr;
	}

	UInventoryComponent* GetTalentInventory(const URobotTalentTreeComponent* Component)
	{
		ARobotPlayerState* PlayerState = GetTalentPlayerState(Component);
		return PlayerState ? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	}

	bool IsLocalTalentController(const URobotTalentTreeComponent* Component)
	{
		const ARobotPlayerState* PlayerState = GetTalentPlayerState(Component);
		const APlayerController* Controller = PlayerState
			? Cast<APlayerController>(PlayerState->GetPlayerController()) : nullptr;
		return IsValid(Controller) && Controller->IsLocalController();
	}
}

URobotTalentTreeComponent::URobotTalentTreeComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
}

void URobotTalentTreeComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(URobotTalentTreeComponent, bTalentTreeInitialized);
	DOREPLIFETIME(URobotTalentTreeComponent, ReplicatedPermissionPool);
	DOREPLIFETIME(URobotTalentTreeComponent, ReplicatedFunctionValues);
}

void URobotTalentTreeComponent::OnRep_TalentPermissionPool()
{
	OnTalentTreeChanged.Broadcast();
}

void URobotTalentTreeComponent::OnRep_TalentTreeInitialized()
{
	OnTalentTreeChanged.Broadcast();
}

void URobotTalentTreeComponent::OnRep_TalentFunctionValues()
{
	RebuildFunctionValueCache();
	if (const ARobotPlayerState* PlayerState = GetTalentPlayerState(this))
	{
		if (URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent())
		{
			ASC->Server_RefreshTotalAttributeState();
		}
	}
	OnTalentTreeChanged.Broadcast();
}

void URobotTalentTreeComponent::RebuildFunctionValueCache()
{
	FunctionValueCache.Reset();
	for (const FRobotTalentFunctionValue& Entry : ReplicatedFunctionValues)
	{
		if (Entry.FunctionType.IsValid() && FMath::IsFinite(Entry.Value) && Entry.Value >= 0.0f)
		{
			FunctionValueCache.Add(Entry.FunctionType, Entry.Value);
		}
	}
}

int32 URobotTalentTreeComponent::GetTalentLevel(const FGameplayTag Node) const
{
	return ReplicatedPermissionPool.FindLevel(Node);
}

bool URobotTalentTreeComponent::IsTalentNodeUnlocked(const FGameplayTag Node) const
{
	if (!Node.IsValid())
	{
		return false;
	}
	if (const UTalentTreeSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr)
	{
		return Subsystem->IsNodeUnlocked(ReplicatedPermissionPool, Node);
	}
	return ReplicatedPermissionPool.Contains(Node);
}

bool URobotTalentTreeComponent::HasTalentPermission(const FGameplayTag Node, const int32 MinimumLevel) const
{
	return bTalentTreeInitialized && Node.IsValid() && MinimumLevel >= 0
		&& ReplicatedPermissionPool.FindLevel(Node) >= MinimumLevel;
}

float URobotTalentTreeComponent::GetTalentAttributeValue(const FGameplayTag Attribute) const
{
	const ARobotPlayerState* PlayerState = GetTalentPlayerState(this);
	const URobotAbilitySystemComponent* ASC = PlayerState ? PlayerState->GetRobotAbilitySystemComponent() : nullptr;
	const UTalentAttributeContainer* Attributes = ASC ? ASC->GetTalentAttributeContainer() : nullptr;
	return Attributes && Attribute.IsValid() ? Attributes->GetCurrentXAttr(Attribute) : 0.0f;
}

int32 URobotTalentTreeComponent::GetInventorySlotBonusFromTalentLevel() const
{
	return FMath::Max(0, FMath::FloorToInt(GetTalentFunctionValue(TalentFunctionTags::InventorySlots)));
}

float URobotTalentTreeComponent::GetTalentFunctionValue(const FGameplayTag FunctionType) const
{
	const float* Found = FunctionValueCache.Find(FunctionType);
	return Found && FMath::IsFinite(*Found) ? FMath::Max(0.0f, *Found) : 0.0f;
}

int32 URobotTalentTreeComponent::GetMechanicalCoreSlotCount() const
{
	return FMath::Max(0, FMath::FloorToInt(GetTalentFunctionValue(TalentFunctionTags::CoreSlots)));
}

int32 URobotTalentTreeComponent::GetDataParsingLevel() const
{
	return FMath::Max(0, FMath::FloorToInt(GetTalentFunctionValue(TalentFunctionTags::DataParsingLevel)));
}

float URobotTalentTreeComponent::GetCarryCapacityBonus() const
{
	return GetTalentFunctionValue(TalentFunctionTags::CarryCapacity);
}

float URobotTalentTreeComponent::GetMoveSpeedBonus() const
{
	return GetTalentFunctionValue(TalentFunctionTags::MoveSpeed);
}

bool URobotTalentTreeComponent::Client_HasTalentUpgradeItems(const FGameplayTag Node,
	const int32 TargetLevel) const
{
	if (!bTalentTreeInitialized || !Node.IsValid())
	{
		return false;
	}
	const UTalentTreeSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr;
	UInventoryComponent* Inventory = GetTalentInventory(this);
	if (!Subsystem || !Inventory)
	{
		return false;
	}
	FTalentTreeConfig Config;
	int32 ResolvedLevel = TargetLevel;
	ETalentTreeRequestResult Failure = ETalentTreeRequestResult::InvalidConfig;
	if (ResolvedLevel == INDEX_NONE
		&& !Subsystem->ResolveNextUpgrade(ReplicatedPermissionPool, Node, Config, ResolvedLevel, Failure))
	{
		return false;
	}
	if (ResolvedLevel != INDEX_NONE
		&& !Subsystem->GetTalentConfigByNodeAndLevel(Node, ResolvedLevel, Config))
	{
		return false;
	}
	return Subsystem->HasUpgradeItems(Inventory, Config);
}

bool URobotTalentTreeComponent::Client_CanUpgradeTalentNode(const FGameplayTag Node) const
{
	if (!RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		|| !IsLocalTalentController(this) || !bTalentTreeInitialized || !Node.IsValid())
	{
		return false;
	}
	const UTalentTreeSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr;
	UInventoryComponent* Inventory = GetTalentInventory(this);
	if (!Subsystem || !Inventory)
	{
		return false;
	}
	FTalentTreeConfig Config;
	int32 TargetLevel = INDEX_NONE;
	ETalentTreeRequestResult Failure = ETalentTreeRequestResult::InvalidConfig;
	return Subsystem->ResolveNextUpgrade(ReplicatedPermissionPool, Node, Config, TargetLevel, Failure)
		&& Subsystem->HasUpgradeItems(Inventory, Config);
}

bool URobotTalentTreeComponent::Client_PrepareBuildingUpgrade(const FGameplayTag Node,
	int32& OutRequestId)
{
	OutRequestId = AllocateTalentRequestId();
	if (!Client_CanUpgradeTalentNode(Node))
	{
		BroadcastClientRejected(OutRequestId, Node, INDEX_NONE,
			ETalentTreeRequestResult::ClientRejected);
		return false;
	}
	return true;
}

bool URobotTalentTreeComponent::Server_InitializeTalentTree(const FRobotTalentPermissionPool& InPool,
	const TMap<FGameplayTag, float>* /*SavedAttributes*/)
{
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		return false;
	}
	const bool bWasInitialized = bTalentTreeInitialized;
	const FRobotTalentPermissionPool PreviousPool = ReplicatedPermissionPool;
	const TArray<FRobotTalentFunctionValue> PreviousFunctionValues = ReplicatedFunctionValues;
	ReplicatedPermissionPool = InPool;
	bTalentTreeInitialized = true;
	ARobotPlayerState* PlayerState = GetTalentPlayerState(this);
	URobotAbilitySystemComponent* ASC = PlayerState ? PlayerState->GetRobotAbilitySystemComponent() : nullptr;
	// 天赋属性是权限池与当前配置的派生结果。存档快照仅用于旧版本兼容，不能覆盖当前配置。
	// 这样调整天赋数值或新增 TalentTree 属性后，已有玩家也会在登录时立即获得正确结果。
	const bool bAttributesInitialized = ASC && Server_RebuildAttributeBonuses(bWasInitialized);
	if (!bAttributesInitialized)
	{
		ReplicatedPermissionPool = PreviousPool;
		ReplicatedFunctionValues = PreviousFunctionValues;
		RebuildFunctionValueCache();
		bTalentTreeInitialized = bWasInitialized;
		return false;
	}
	if (UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>())
	{
		Inventory->Server_RebuildInventorySize();
	}
	if (UMechanicalCoreSubsystem* Cores = GetWorld()->GetGameInstance()->GetSubsystem<UMechanicalCoreSubsystem>())
	{
		Cores->RefreshEquippedCoreRuntime(PlayerState->GetUniqueId());
	}
	if (AActor* OwnerActor = GetOwner())
	{
		OwnerActor->ForceNetUpdate();
	}
	OnTalentTreeChanged.Broadcast();
	return true;
}

bool URobotTalentTreeComponent::BuildTalentAttributes(TMap<FGameplayTag, float>& OutAttributes) const
{
	TArray<FRobotTalentFunctionValue> UnusedFunctions;
	return BuildTalentRuntime(OutAttributes, UnusedFunctions);
}

bool URobotTalentTreeComponent::BuildTalentRuntime(TMap<FGameplayTag, float>& OutAttributes,
	TArray<FRobotTalentFunctionValue>& OutFunctionValues) const
{
	OutAttributes.Reset();
	OutFunctionValues.Reset();
	TMap<FGameplayTag, float> FunctionTotals;
	const UTalentTreeSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr;
	if (!Subsystem)
	{
		return false;
	}
	for (const FRobotTalentPermissionAttribute& Permission : ReplicatedPermissionPool.Attributes)
	{
		for (int32 Level = 0; Level <= Permission.Level; ++Level)
		{
			FTalentTreeConfig Config;
			if (!Subsystem->GetTalentConfigByNodeAndLevel(Permission.Node, Level, Config))
			{
				return false;
			}
			if (Config.FunctionType.IsValid())
			{
				float& FunctionValue = FunctionTotals.FindOrAdd(Config.FunctionType);
				if (FunctionValue > MAX_flt - Config.LevelValue) return false;
				FunctionValue += Config.LevelValue;
				FGameplayTag Attribute;
				if (Config.FunctionType == TalentFunctionTags::BaseAttribute) Attribute = Config.TargetAttribute;
				if (Attribute.IsValid())
				{
					float& Value = OutAttributes.FindOrAdd(Attribute);
					if (Value > MAX_flt - Config.LevelValue) return false;
					Value += Config.LevelValue;
				}
			}
		}
	}
	FunctionTotals.KeySort([](const FGameplayTag& A, const FGameplayTag& B)
	{
		return A.ToString() < B.ToString();
	});
	for (const TPair<FGameplayTag, float>& Pair : FunctionTotals)
	{
		FRobotTalentFunctionValue& Entry = OutFunctionValues.AddDefaulted_GetRef();
		Entry.FunctionType = Pair.Key;
		Entry.Value = Pair.Value;
	}
	return true;
}

bool URobotTalentTreeComponent::Server_RebuildAttributeBonuses(const bool bPersistRuntimeData)
{
	ARobotPlayerState* PlayerState = GetTalentPlayerState(this);
	UTalentTreeSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>() : nullptr;
	URobotAbilitySystemComponent* ASC = PlayerState ? PlayerState->GetRobotAbilitySystemComponent() : nullptr;
	if (!PlayerState || !PlayerState->HasAuthority() || !Subsystem || !ASC)
	{
		return false;
	}
	TMap<FGameplayTag, float> TotalIncrements;
	TArray<FRobotTalentFunctionValue> FunctionValues;
	if (!BuildTalentRuntime(TotalIncrements, FunctionValues)) return false;
	ReplicatedFunctionValues = MoveTemp(FunctionValues);
	RebuildFunctionValueCache();
	if (!ASC->Server_SetTalentAttributes(TotalIncrements)) return false;
	if (UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>())
	{
		if (!Inventory->Server_RebuildInventorySize()) return false;
	}
	if (bPersistRuntimeData)
	{
		if (UPlayerDataSubsystem* PlayerData = GetWorld()->GetGameInstance()
			->GetSubsystem<UPlayerDataSubsystem>())
		{
			PlayerData->Server_SaveRuntimeData(PlayerState->GetUniqueId());
		}
	}
	return true;
}

void URobotTalentTreeComponent::Client_TalentTreeRequestResult_Implementation(const int32 RequestId,
	const FGameplayTag Node, const int32 Level, const ETalentTreeRequestResult Result)
{
	OnTalentTreeRequestResult.Broadcast(RequestId, Node, Level, Result);
	if (Result == ETalentTreeRequestResult::Completed || Result == ETalentTreeRequestResult::SaveFailed)
	{
		OnTalentTreeChanged.Broadcast();
	}
	if (Result == ETalentTreeRequestResult::Accepted || Result == ETalentTreeRequestResult::Completed)
	{
		return;
	}

	FText Message = NSLOCTEXT("RobotPrompt", "TalentUpgradeRejected", "天赋升级失败：服务器拒绝了当前请求。 ");
	switch (Result)
	{
	case ETalentTreeRequestResult::NotReady:
		Message = NSLOCTEXT("RobotPrompt", "TalentNotReady", "天赋数据尚未准备完成，请稍后重试。 ");
		break;
	case ETalentTreeRequestResult::InvalidConfig:
		Message = NSLOCTEXT("RobotPrompt", "TalentInvalidConfig", "天赋配置无效，无法完成升级。 ");
		break;
	case ETalentTreeRequestResult::NodeLocked:
		Message = NSLOCTEXT("RobotPrompt", "TalentNodeLocked", "该天赋尚未解锁，请先完成前置节点。 ");
		break;
	case ETalentTreeRequestResult::LevelMax:
		Message = NSLOCTEXT("RobotPrompt", "TalentLevelMax", "该天赋已达到最高等级。 ");
		break;
	case ETalentTreeRequestResult::NeedItemMissing:
		Message = NSLOCTEXT("RobotPrompt", "TalentItemMissing", "天赋升级材料不足。 ");
		break;
	case ETalentTreeRequestResult::AlreadyProcessing:
		Message = NSLOCTEXT("RobotPrompt", "TalentAlreadyProcessing", "另一个天赋事务正在处理中，请稍后重试。 ");
		break;
	case ETalentTreeRequestResult::SaveFailed:
		Message = NSLOCTEXT("RobotPrompt", "TalentSaveFailed", "天赋升级未能保存，材料事务已进入恢复流程。 ");
		break;
	default:
		break;
	}
	if (ARobotPlayerState* State = GetTalentPlayerState(this))
	{
		if (ARobotPlayerController* Controller = State->GetRobotPlayerController())
		{
			Controller->NotifyClientPrompt(TEXT("Talent.UpgradeFailed"), Message,
				ERobotPromptSeverity::Error, RequestId);
		}
	}
}

int32 URobotTalentTreeComponent::AllocateTalentRequestId()
{
	if (NextTalentRequestId <= 0)
	{
		NextTalentRequestId = 1;
	}
	const int32 RequestId = NextTalentRequestId++;
	if (NextTalentRequestId <= 0)
	{
		NextTalentRequestId = 1;
	}
	return RequestId;
}

void URobotTalentTreeComponent::BroadcastClientRejected(const int32 RequestId, const FGameplayTag Node,
	const int32 Level, const ETalentTreeRequestResult Result)
{
	OnTalentTreeRequestResult.Broadcast(RequestId, Node, Level, Result);
}

