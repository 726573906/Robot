// Fill out your copyright notice in the Description page of Project Settings.


#include "RobotPlayerState.h"

#include "ModuleSubsystem.h"
#include "RobotPlayerController.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/World/WorldContextSubsystem.h"
#include "Robot/Modules/MechanicalCore/MechanicalCoreSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/Player/PlayerDataSubsystem.h"
#include "Robot/Modules/Module/ModuleId/RobotModuleId.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"
#include "Robot/Modules/Task/Cfgs/TaskComponentConfig.h"
#include "Robot/Modules/TalentTree/TalentTreeComponent.h"
#include "Robot/Modules/TalentTree/TalentTreeSubsystem.h"
#include "Robot/Modules/Buildings/BuildingComponent.h"
#include "Robot/Modules/ShopNPC/CurrencyComponent.h"
#include "Robot/Modules/ShopNPC/CurrencySubsystem.h"
#include "Robot/Modules/ShopNPC/BankActorComponent.h"
#include "Robot/Modules/MiniGames/MiniGameComponent.h"
#include "Robot/Modules/Pet/PetSubsystem.h"
#include "Net/UnrealNetwork.h"

namespace
{
	void NotifyPlayerRequestFailure(ARobotPlayerState* State, const FName Code, const FText& Message)
	{
		if (ARobotPlayerController* Controller = State ? State->GetRobotPlayerController() : nullptr)
		{
			Controller->NotifyClientPrompt(Code, Message);
		}
	}
}

ARobotPlayerState::ARobotPlayerState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	AbilitySystemComponent = ObjectInitializer.CreateDefaultSubobject<URobotAbilitySystemComponent>(this, TEXT("AbilitySystemComponent"));
	AbilitySystemComponent->SetIsReplicated(true);
	AbilitySystemComponent->SetReplicationMode(EGameplayEffectReplicationMode::Mixed);
	TalentTreeComponent = ObjectInitializer.CreateDefaultSubobject<URobotTalentTreeComponent>(this, TEXT("TalentTreeComponent"));
	BuildingComponent = ObjectInitializer.CreateDefaultSubobject<UBuildingComponent>(this, TEXT("BuildingComponent"));
	CurrencyComponent = ObjectInitializer.CreateDefaultSubobject<UCurrencyComponent>(this, TEXT("CurrencyComponent"));
	BankComponent = ObjectInitializer.CreateDefaultSubobject<UBankActorComponent>(this, TEXT("BankComponent"));
	MiniGameComponent = ObjectInitializer.CreateDefaultSubobject<UMiniGameComponent>(this, TEXT("MiniGameComponent"));
	BuildingComponent->SetIsReplicated(true);
	TalentTreeComponent->SetIsReplicated(true);
	//有这个能力的时候添加
	// UAttributeSet* NewSet = NewObject<UAttributeSet>(this, URobotHealthSet::StaticClass(), TEXT("RobotHealthSet"));
	// AbilitySystemComponent->AddAttributeSetSubobject(NewSet);
}

void ARobotPlayerState::PostInitializeComponents()
{
	Super::PostInitializeComponents();
	if (!IsValid(AbilitySystemComponent))
	{
		UE_LOG(LogTemp, Error, TEXT("PlayerState 缺少 AbilitySystemComponent，跳过能力初始化。"));
		return;
	}
	AbilitySystemComponent->InitAbilityActorInfo(this, GetPawn());

	Init();
}

void ARobotPlayerState::ClientInitialize(AController* C)
{
	Super::ClientInitialize(C);
}

void ARobotPlayerState::BeginPlay()
{
	Super::BeginPlay();
}

void ARobotPlayerState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ARobotPlayerState, bMiniGameLocked);
	DOREPLIFETIME(ARobotPlayerState, PlayerAccountId);
}

void ARobotPlayerState::Server_SetPlayerAccountId(const FString& InPlayerAccountId)
{
	if (HasAuthority() && RobotPlayerIdentity::IsValidServerPlayerId(InPlayerAccountId))
	{
		PlayerAccountId = InPlayerAccountId;
	}
}

ARobotCharacter* ARobotPlayerState::GetRobotCharacter() const
{
	return Cast<ARobotCharacter>(GetPawn());
}

ARobotPlayerController* ARobotPlayerState::GetRobotPlayerController() const
{
	return Cast<ARobotPlayerController>(GetPlayerController());
}

void ARobotPlayerState::Init()
{
	InitGameLayer();
	UDataAssetSubsystem* DataAssetSubsystem = GetGameInstance()->GetSubsystem<UDataAssetSubsystem>();
	if (!DataAssetSubsystem)
	{
		UE_LOG(LogTemp, Error, TEXT("PlayerState 找不到 DataAssetSubsystem，跳过数据资产初始化。"));
		return;
	}
	DataAssetSubsystem->DataAssetLoaded.AddDynamic(this, &ARobotPlayerState::OnDataAssetLoaded);
	InitDataAsset();
}

void ARobotPlayerState::OnModuleInit()
{
	UModuleSubsystem* ModuleSubsystem = GetGameInstance()->GetSubsystem<UModuleSubsystem>();
	if (!ModuleSubsystem)
	{
		UE_LOG(LogTemp, Warning, TEXT("PlayerState 找不到 ModuleSubsystem，跳过客户端模块初始化。"));
		return;
	}
	ModuleSubsystem->ShowPanel(RobotModuleId::ModuleId_Base_StartGame);
}

void ARobotPlayerState::InitGameLayer()
{
	//只有客户端需要执行
	if (GetNetMode() == NM_Standalone || GetNetMode() == NM_Client)
	{
		// 只在客户端调用
		UModuleSubsystem* ModuleSubsystem = GetGameInstance()->GetSubsystem<UModuleSubsystem>();
		if (!ModuleSubsystem)
		{
			UE_LOG(LogTemp, Warning, TEXT("PlayerState 找不到 ModuleSubsystem，跳过 GameLayer 初始化。"));
			return;
		}
		ModuleSubsystem->OnModuleInit.AddDynamic(this, &ARobotPlayerState::OnModuleInit);
		ModuleSubsystem->InitGameLayer();
	}
}

void ARobotPlayerState::InitDataAsset()
{
	UDataAssetSubsystem* DataAssetSubsystem = GetGameInstance()->GetSubsystem<UDataAssetSubsystem>();
	if (!DataAssetSubsystem)
	{
		UE_LOG(LogTemp, Error, TEXT("PlayerState 找不到 DataAssetSubsystem，跳过数据资产请求。"));
		return;
	}
	DataAssetSubsystem->Init();
}

void ARobotPlayerState::OnDataAssetLoaded()
{
	//只能在服务器执行
	if (HasAuthority())
	{
		if (UPlayerComponentDataAsset* PlayerComponentDataAsset = GetPlayerComponentDataAsset())
		{
			for (const auto& ComponentClass : PlayerComponentDataAsset->GetComponentClasses())
			{
				// 固定组件由 PlayerState 构造，避免数据资产重复创建第二个实例。
				if (ComponentClass == URobotTalentTreeComponent::StaticClass()
					|| ComponentClass == UBuildingComponent::StaticClass())
				{
					continue;
				}
				const auto Component = NewObject<UGameFrameworkComponent>(this, ComponentClass);
				Component->SetIsReplicated(true);
				Component->RegisterComponent();
				AddInstanceComponent(Component);
			}
		}
		InitTaskComponent();
		if (UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>())
		{
			InventorySubsystem->InitializePlayerInventory(this);
		}
		if (UCurrencySubsystem* CurrencySubsystem = GetGameInstance()->GetSubsystem<UCurrencySubsystem>())
		{
			CurrencySubsystem->InitializePlayerCurrency(this);
		}
	}
}

void ARobotPlayerState::InitTaskComponent()
{
	if (const UTaskConfigDataAsset* TaskConfigDataAsset = GetTaskConfigDataAsset())
	{
		if (const TObjectPtr<UDataTable> TaskComponentConfigDataTable = TaskConfigDataAsset->TaskComponentConfigDataTable)
		{
			for (const auto& Key : TaskComponentConfigDataTable->GetRowNames())
			{
				if (const auto Cfg = TaskComponentConfigDataTable->FindRow<FTaskComponentConfig>(Key, ""))
				{
					if (!Cfg->TaskDataTable)
					{
						UE_LOG(LogTemp, Error, TEXT("任务组件配置缺少 TaskDataTable，Row=%s"), *Key.ToString());
						continue;
					}
					const TSubclassOf<UBaseTaskComponent> ComponentClass = Cfg->TaskComponentClass
						? Cfg->TaskComponentClass : TSubclassOf<UBaseTaskComponent>(UBaseTaskComponent::StaticClass());
					const auto Component = NewObject<UBaseTaskComponent>(this, ComponentClass);
					Component->SetIsReplicated(true);
					Component->TaskConfigKey = Key;
					Component->RegisterComponent();
					AddInstanceComponent(Component);
				}
			}
			return;
		}
		UE_LOG(LogTemp, Error, TEXT("RobotTaskConfigDataAsset 缺少 TaskComponentConfigDataTable。"));
		return;
	}
	UE_LOG(LogTemp, Error, TEXT("未加载 RobotTaskConfigDataAsset，任务组件不会创建。"));
}

void ARobotPlayerState::Req_QuitGame_Implementation()
{
	if (!HasAuthority() || !GetUniqueId().IsValid()) return;
	UServerSubsystem* Server = GetGameInstance() ? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!Server || !Server->QuitGame(GetUniqueId(), true))
	{
		if (ARobotPlayerController* Controller = GetRobotPlayerController())
		{
			Controller->NotifyClientPrompt(TEXT("Save.ExitRequestRejected"),
				FText::FromString(TEXT("当前不能开始退出保存，请稍后再次尝试。")),
				ERobotPromptSeverity::Warning);
		}
	}
}

void ARobotPlayerState::HandleServerDeath(const bool bPersistRuntime,
	const TFunction<void(bool, bool)>& Completion)
{
	if (UPetSubsystem* PetSubsystem = GetGameInstance()->GetSubsystem<UPetSubsystem>())
	{
		PetSubsystem->HandlePlayerDeath(GetUniqueId());
	}
	if (!HasAuthority() || !AbilitySystemComponent
		|| AbilitySystemComponent->DeathState != ERobotDeathState::Death)
	{
		if (Completion) Completion(false, true);
		return;
	}
	if (bDeathPreparationPending)
	{
		if (Completion)
		{
			PendingDeathDropCallbacks.Add(Completion);
		}
		return;
	}
	if (bDeathDropRequested || bDeathDropCommitted)
	{
		HandleServerManualReviveDrop(Completion);
		return;
	}
	const ARobotCharacter* RobotCharacter = GetRobotCharacter();
	if (!RobotCharacter)
	{
		if (Completion) Completion(false, true);
		ScheduleDeathDropRetry();
		return;
	}
	PendingDeathTransform = RobotCharacter->GetActorTransform();
	bHasPendingDeathTransform = true;
	bDeathPreparationPending = true;
	bDeathTalentResetPrepared = false;
	if (bPersistRuntime)
	{
		if (UPlayerDataSubsystem* PlayerData = GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>())
		{
			PlayerData->Server_SaveRuntimeData(GetUniqueId());
		}
	}
	UTalentTreeSubsystem* TalentTree = GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>();
	if (!TalentTree)
	{
		bDeathPreparationPending = false;
		if (Completion) Completion(false, true);
		ScheduleDeathDropRetry();
		return;
	}
	const TWeakObjectPtr<ARobotPlayerState> WeakThis(this);
	TalentTree->Server_PrepareDeathReset(GetUniqueId(),
		[WeakThis, Completion](const bool bTalentSaved)
	{
		ARobotPlayerState* State = WeakThis.Get();
		if (!State || !bTalentSaved)
		{
			if (State)
			{
				State->bDeathPreparationPending = false;
				State->bDeathTalentResetPrepared = false;
				State->CompletePendingDeathDropCallbacks(false, true);
				State->ScheduleDeathDropRetry();
			}
			if (Completion) Completion(false, true);
			return;
		}
		State->bDeathPreparationPending = false;
		State->bDeathTalentResetPrepared = true;
		State->HandleServerManualReviveDrop(
			[Completion](const bool bDropSucceeded, const bool bCanRestoreSource)
		{
			if (Completion) Completion(bDropSucceeded, bCanRestoreSource);
		});
	});
}

void ARobotPlayerState::CompletePendingDeathDropCallbacks(const bool bSucceeded,
	const bool bCanRestoreSource)
{
	TArray<TFunction<void(bool, bool)>> Callbacks = MoveTemp(PendingDeathDropCallbacks);
	PendingDeathDropCallbacks.Reset();
	for (const TFunction<void(bool, bool)>& PendingCallback : Callbacks)
	{
		if (PendingCallback) PendingCallback(bSucceeded, bCanRestoreSource);
	}
}

void ARobotPlayerState::ScheduleDeathDropRetry()
{
	if (!HasAuthority() || !GetWorld()
		|| GetWorld()->GetTimerManager().IsTimerActive(DeathDropRetryTimer))
	{
		return;
	}
	const TWeakObjectPtr<ARobotPlayerState> WeakThis(this);
	GetWorld()->GetTimerManager().SetTimer(DeathDropRetryTimer,
		[WeakThis]()
		{
			if (ARobotPlayerState* State = WeakThis.Get())
			{
				if (State->AbilitySystemComponent
					&& State->AbilitySystemComponent->DeathState == ERobotDeathState::Death)
				{
					State->HandleServerManualReviveDrop(TFunction<void(bool, bool)>());
				}
			}
		}, 1.0f, false);
}

void ARobotPlayerState::HandleServerRelife(const bool bPersistRuntime)
{
	if (HasAuthority())
	{
		bHasPendingDeathTransform = false;
		bDeathPreparationPending = false;
		bDeathTalentResetPrepared = false;
		bDeathDropRequested = false;
		bDeathDropCommitted = false;
		bDeathDropRequiresRecovery = false;
		if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(DeathDropRetryTimer);
		PendingDeathDropCallbacks.Reset();
		if (bPersistRuntime)
		{
			if (UPlayerDataSubsystem* PlayerData = GetGameInstance()->GetSubsystem<UPlayerDataSubsystem>())
			{
				PlayerData->Server_SaveRuntimeData(GetUniqueId());
			}
		}
	}
}

void ARobotPlayerState::HandleServerManualReviveDrop(
	const TFunction<void(bool, bool)>& Callback)
{
	if (!HasAuthority())
	{
		if (Callback) Callback(false, true);
		return;
	}
	if (!bHasPendingDeathTransform)
	{
		// 服务重启后运行时标志会重建；重新捕获死亡点并续接已有天赋/世界箱事务。
		HandleServerDeath(false, Callback);
		return;
	}
	if (!bDeathTalentResetPrepared)
	{
		// 天赋清空保存失败或服务器重启后，必须先恢复/重试天赋事务，再允许创建死亡箱或复活。
		HandleServerDeath(false, Callback);
		return;
	}
	if (Callback)
	{
		PendingDeathDropCallbacks.Add(Callback);
	}
	if (bDeathDropCommitted)
	{
		CompletePendingDeathDropCallbacks(true, false);
		return;
	}
	if (bDeathDropRequested)
	{
		return;
	}
	const FUniqueNetIdRepl& UserId = GetUniqueId();
	const UServerSubsystem* Server = GetGameInstance()->GetSubsystem<UServerSubsystem>();
	UPlayerStateSubsystem* StateSubsystem = GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>();
	if (!UserId.IsValid() || !Server || !Server->IsPlayerReady(UserId) || !StateSubsystem)
	{
		CompletePendingDeathDropCallbacks(false, true);
		ScheduleDeathDropRetry();
		return;
	}
	bDeathDropRequested = true;
	TArray<FItemData> TalentDropItems;
	FString DeathTransactionId;
	if (UTalentTreeSubsystem* TalentTree = GetGameInstance()->GetSubsystem<UTalentTreeSubsystem>())
	{
		TalentTree->GetPendingDeathDropItems(UserId, TalentDropItems, DeathTransactionId);
	}
	if (DeathTransactionId.IsEmpty())
	{
		bDeathDropRequested = false;
		bDeathTalentResetPrepared = false;
		CompletePendingDeathDropCallbacks(false, true);
		ScheduleDeathDropRetry();
		return;
	}
	const TWeakObjectPtr<ARobotPlayerState> WeakThis(this);
	StateSubsystem->Server_PlayerDeathDropWithCallback(UserId, this, PendingDeathTransform,
		[WeakThis](const bool bSucceeded, const bool bCanRestoreSource)
		{
			if (ARobotPlayerState* State = WeakThis.Get())
			{
				State->bDeathDropCommitted = bSucceeded;
				if (!bSucceeded)
				{
					// 无论源数据是否已修改，后续都重新进入事务恢复入口；子系统会按日志接管，禁止盲目新建。
					State->bDeathDropRequested = false;
					State->bDeathDropRequiresRecovery = !bCanRestoreSource;
					if (!bCanRestoreSource)
					{
						State->ScheduleDeathDropRetry();
						return;
					}
					State->CompletePendingDeathDropCallbacks(false, true);
					State->ScheduleDeathDropRetry();
					return;
				}
				else
				{
					State->bDeathDropRequiresRecovery = false;
					if (State->GetWorld()) State->GetWorld()->GetTimerManager().ClearTimer(State->DeathDropRetryTimer);
				}
				State->CompletePendingDeathDropCallbacks(true, false);
			}
		}, TalentDropItems, DeathTransactionId);
}

void ARobotPlayerState::Req_ManualRevive_Implementation()
{
	const bool bAccepted = HasAuthority() && AbilitySystemComponent
		&& AbilitySystemComponent->Server_RequestManualRevive();
	if (!bAccepted)
	{
		NotifyPlayerRequestFailure(this, TEXT("Death.ManualReviveRejected"),
			NSLOCTEXT("RobotPrompt", "ManualReviveRejected",
				"无法重生：当前并非可重生的濒死状态，或重生费用、存档事务尚未准备完成。"));
	}
}

bool ARobotPlayerState::CanPerformGameplayActions() const
{
	return !bMiniGameLocked && AbilitySystemComponent && AbilitySystemComponent->CanPerformGameplayActions();
}

bool ARobotPlayerState::Server_TryLockMiniGame()
{
	if (!HasAuthority() || bMiniGameLocked)
	{
		return false;
	}
	ARobotPlayerController* Controller = GetRobotPlayerController();
	// 小游戏在 Controller 上独立持锁，可与副本流送锁并存，互不释放对方状态。
	if (!Controller || !Controller->Server_LockHeroForMiniGame())
	{
		return false;
	}
	bMiniGameLocked = true;
	return true;
}

void ARobotPlayerState::Server_UnlockMiniGame()
{
	if (!HasAuthority() || !bMiniGameLocked)
	{
		return;
	}
	bMiniGameLocked = false;
	if (ARobotPlayerController* Controller = GetRobotPlayerController())
	{
		Controller->Server_UnlockHeroForMiniGame();
	}
}

void ARobotPlayerState::Req_ReviveTeammate_Implementation(ARobotPlayerState* TargetPlayerState)
{
	if (!HasAuthority() || !CanPerformGameplayActions()
		|| !IsValid(TargetPlayerState) || TargetPlayerState == this)
	{
		NotifyPlayerRequestFailure(this, TEXT("Death.TeammateReviveRejected"),
			NSLOCTEXT("RobotPrompt", "TeammateReviveInvalidTarget", "无法救援：目标或当前角色状态无效。"));
		return;
	}
	if (URobotAbilitySystemComponent* TargetASC = TargetPlayerState->GetRobotAbilitySystemComponent())
	{
		if (TargetASC->Server_RequestTeammateRevive(this))
		{
			return;
		}
	}
	NotifyPlayerRequestFailure(this, TEXT("Death.TeammateReviveRejected"),
		NSLOCTEXT("RobotPrompt", "TeammateReviveRejected",
			"救援失败：目标不在濒死状态、距离不足或所需恢复物品不可用。"));
}

void ARobotPlayerState::Req_UseEnergyRecoveryItem_Implementation(const FString& ItemId, const int64 Count)
{
	const bool bAccepted = HasAuthority() && CanPerformGameplayActions() && AbilitySystemComponent
		&& AbilitySystemComponent->Server_UseEnergyRecoveryItem(ItemId, Count);
	if (!bAccepted)
	{
		NotifyPlayerRequestFailure(this, TEXT("Energy.RecoveryRejected"),
			NSLOCTEXT("RobotPrompt", "EnergyRecoveryRejected",
				"能量恢复失败：物品、数量、背包或当前角色状态无效。"));
	}
}

void ARobotPlayerState::Req_EquipMechanicalCore_Implementation(const FString& CoreItemId,
	const int32 PreferredSlot)
{
	NotifyPlayerRequestFailure(this, TEXT("MechanicalCore.StationRequired"),
		NSLOCTEXT("RobotPrompt", "MechanicalCoreStationRequired",
			"核心安装必须通过核心维修台完成。"));
}

void ARobotPlayerState::Req_UnequipMechanicalCore_Implementation(const int32 SlotIndex)
{
	NotifyPlayerRequestFailure(this, TEXT("MechanicalCore.StationRequired"),
		NSLOCTEXT("RobotPrompt", "MechanicalCoreStationRequired",
			"核心卸载必须通过核心维修台完成。"));
}

CONFIG_DATA_ASSET(ARobotPlayerState, PlayerComponentDataAsset, UPlayerComponentDataAsset::GetPlayerComponentDataAssetName())
CONFIG_DATA_ASSET(ARobotPlayerState, TaskConfigDataAsset, UTaskConfigDataAsset::GetTaskConfigDataAssetName())
