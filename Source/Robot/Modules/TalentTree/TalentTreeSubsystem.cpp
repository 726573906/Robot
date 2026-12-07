// Fill out your copyright notice in the Description page of Project Settings.

#include "TalentTreeSubsystem.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

#include "Data/TalentTreeConfigDataAsset.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/Character/AbilitySystem/RobotAbilitySystemComponent.h"
#include "Robot/Modules/TalentTree/Attribute/TalentAttributeContainer.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/TalentTree/SaveGame/TalentTreeSaveGame.h"
#include "Robot/Modules/TalentTree/TalentTreeComponent.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"

namespace
{
	const FName TalentTreeSaveParticipant(TEXT("TalentTree"));

	bool IsUnlockReferenceFor(const FTalentTreeConfig& SourceConfig, const FTalentTreeConfig& TargetConfig)
	{
		for (const FString& UnlockId : SourceConfig.UnlockId)
		{
			if (UnlockId == TargetConfig.Key || UnlockId == TargetConfig.Node.ToString())
			{
				return true;
			}
		}
		return false;
	}
}

void UTalentTreeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	BindServer(Collection);
}

void UTalentTreeSubsystem::Deinitialize()
{
	if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
	{
		ServerSubsystem->OnServerStartGame.RemoveAll(this);
		ServerSubsystem->OnServerQuitGame.RemoveAll(this);
		ServerSubsystem->OnServerPlayerReady.RemoveAll(this);
	}
	ActiveTransactions.Reset();
	Super::Deinitialize();
}

FString UTalentTreeSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_TalentTree);
}

TSubclassOf<UBaseSaveGame> UTalentTreeSubsystem::GetSaveGameClass()
{
	return UTalentTreeSaveGame::StaticClass();
}

void UTalentTreeSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	// 当前存档没有需要额外迁移的运行时字段；基础存档层已完成版本校验。
}

UTalentTreeConfigDataAsset* UTalentTreeSubsystem::GetTalentTreeConfigDataAsset() const
{
	if (!GetGameInstance())
	{
		return nullptr;
	}
	if (UDataAssetSubsystem* DataAssets = GetGameInstance()->GetSubsystem<UDataAssetSubsystem>())
	{
		UTalentTreeConfigDataAsset* ConfigAsset = nullptr;
		if (DataAssets->GetConfigDataAsset<UTalentTreeConfigDataAsset>(
			UTalentTreeConfigDataAsset::GetTalentTreeConfigDataAssetName(), ConfigAsset))
		{
			return ConfigAsset;
		}
	}
	return nullptr;
}

bool UTalentTreeSubsystem::GetTalentConfigByKey(const FString& Key, FTalentTreeConfig& OutConfig) const
{
	const UTalentTreeConfigDataAsset* ConfigAsset = GetTalentTreeConfigDataAsset();
	return ConfigAsset && ConfigAsset->GetConfigByKey(Key, OutConfig);
}

bool UTalentTreeSubsystem::GetTalentConfigByNodeAndLevel(const FGameplayTag& Node, const int32 Level,
	FTalentTreeConfig& OutConfig) const
{
	const UTalentTreeConfigDataAsset* ConfigAsset = GetTalentTreeConfigDataAsset();
	return ConfigAsset && ConfigAsset->GetConfigByNodeAndLevel(Node, Level, OutConfig);
}

bool UTalentTreeSubsystem::ValidateTalentConfiguration(FString& OutError) const
{
	const UTalentTreeConfigDataAsset* Configuration = GetTalentTreeConfigDataAsset();
	if (!Configuration)
	{
		OutError = TEXT("缺少主资产 RobotTalentTreeConfigDataAsset。");
		return false;
	}
	return Configuration->ValidateConfigTable(OutError);
}

bool UTalentTreeSubsystem::IsNodeUnlocked(const FRobotTalentPermissionPool& Pool, const FGameplayTag& Node) const
{
	if (!Node.IsValid())
	{
		return false;
	}
	if (Pool.Contains(Node))
	{
		return true;
	}
	FTalentTreeConfig TargetConfig;
	if (!GetTalentConfigByNodeAndLevel(Node, 0, TargetConfig))
	{
		return false;
	}
	const UTalentTreeConfigDataAsset* ConfigAsset = GetTalentTreeConfigDataAsset();
	TArray<FTalentTreeConfig> Configs;
	if (!ConfigAsset || !ConfigAsset->GetAllConfigs(Configs))
	{
		return false;
	}
	bool bHasPrerequisite = false;
	for (const FTalentTreeConfig& SourceConfig : Configs)
	{
		if (!IsUnlockReferenceFor(SourceConfig, TargetConfig))
		{
			continue;
		}
		bHasPrerequisite = true;
		if (Pool.FindLevel(SourceConfig.Node) >= SourceConfig.Level)
		{
			return true;
		}
	}
	return !bHasPrerequisite;
}

bool UTalentTreeSubsystem::ResolveNextUpgrade(const FRobotTalentPermissionPool& Pool, const FGameplayTag& Node,
	FTalentTreeConfig& OutConfig, int32& OutTargetLevel, ETalentTreeRequestResult& OutFailure) const
{
	OutConfig = FTalentTreeConfig();
	OutTargetLevel = INDEX_NONE;
	OutFailure = ETalentTreeRequestResult::InvalidConfig;
	if (!Node.IsValid())
	{
		return false;
	}

	const int32 CurrentLevel = Pool.FindLevel(Node);
	const int32 TargetLevel = CurrentLevel == INDEX_NONE ? 0 : CurrentLevel + 1;
	if (!GetTalentConfigByNodeAndLevel(Node, TargetLevel, OutConfig))
	{
		OutFailure = CurrentLevel == INDEX_NONE
			? ETalentTreeRequestResult::InvalidConfig : ETalentTreeRequestResult::LevelMax;
		return false;
	}

	if (CurrentLevel == INDEX_NONE)
	{
		const UTalentTreeConfigDataAsset* ConfigAsset = GetTalentTreeConfigDataAsset();
		TArray<FTalentTreeConfig> Configs;
		if (!ConfigAsset || !ConfigAsset->GetAllConfigs(Configs))
		{
			OutFailure = ETalentTreeRequestResult::InvalidConfig;
			return false;
		}

		bool bHasPrerequisite = false;
		bool bPrerequisiteSatisfied = false;
		for (const FTalentTreeConfig& SourceConfig : Configs)
		{
			if (!IsUnlockReferenceFor(SourceConfig, OutConfig))
			{
				continue;
			}
			bHasPrerequisite = true;
			if (Pool.FindLevel(SourceConfig.Node) >= SourceConfig.Level)
			{
				bPrerequisiteSatisfied = true;
				break;
			}
		}
		if (bHasPrerequisite && !bPrerequisiteSatisfied)
		{
			OutFailure = ETalentTreeRequestResult::NodeLocked;
			return false;
		}
	}

	OutTargetLevel = TargetLevel;
	OutFailure = ETalentTreeRequestResult::Accepted;
	return true;
}

bool UTalentTreeSubsystem::HasUpgradeItems(const UInventoryComponent* Inventory,
	const FTalentTreeConfig& Config) const
{
	if (!Inventory)
	{
		return false;
	}
	TArray<FIdCount> Costs;
	if (!Config.ParseNeedItems(Costs))
	{
		return false;
	}
	for (const FIdCount& Cost : Costs)
	{
		if (Cost.Id.IsEmpty() || Cost.Count <= 0 || Inventory->ItemDatas.GetCount(Cost.Id) < Cost.Count)
		{
			return false;
		}
	}
	return true;
}

int64 UTalentTreeSubsystem::RollTalentItemDropCount(const int64 ItemCount, const float Probability,
	FRandomStream& RandomStream)
{
	if (ItemCount <= 0 || !FMath::IsFinite(Probability) || Probability <= 0.0f)
	{
		return 0;
	}
	if (Probability >= 1.0f)
	{
		return ItemCount;
	}
	constexpr int64 ExactRollLimit = 1000000;
	if (ItemCount > ExactRollLimit)
	{
		const double Mean = static_cast<double>(ItemCount) * static_cast<double>(Probability);
		const double Variance = Mean * static_cast<double>(1.0f - Probability);
		const double UniformA = FMath::Max(static_cast<double>(RandomStream.FRand()), UE_DOUBLE_SMALL_NUMBER);
		const double UniformB = static_cast<double>(RandomStream.FRand());
		const double StandardNormal = FMath::Sqrt(-2.0 * FMath::Loge(UniformA))
			* FMath::Cos(2.0 * UE_DOUBLE_PI * UniformB);
		const double Sample = Mean + FMath::Sqrt(FMath::Max(0.0, Variance)) * StandardNormal;
		if (Sample <= 0.0) return 0;
		if (Sample >= static_cast<double>(ItemCount)) return ItemCount;
		return static_cast<int64>(FMath::RoundToDouble(Sample));
	}
	int64 Dropped = 0;
	for (int64 Index = 0; Index < ItemCount; ++Index)
	{
		if (RandomStream.FRand() < Probability)
		{
			++Dropped;
		}
	}
	return Dropped;
}

ARobotPlayerState* UTalentTreeSubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!GetWorld() || !GetWorld()->GetGameState() || !UserId.IsValid())
	{
		return nullptr;
	}
	for (APlayerState* Candidate : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* PlayerState = Cast<ARobotPlayerState>(Candidate);
		if (PlayerState && RobotPlayerIdentity::Matches(PlayerState->GetUniqueId(), UserId))
		{
			return PlayerState;
		}
	}
	return nullptr;
}

ETalentTreeRequestResult UTalentTreeSubsystem::Server_BeginTalentUpgrade(const FUniqueNetIdRepl& UserId,
	URobotTalentTreeComponent* Component, const FGameplayTag& Node, const int32 RequestId, int32& OutTargetLevel)
{
	OutTargetLevel = INDEX_NONE;
	if (!UserId.IsValid() || !Component || !Component->GetOwner() || !Component->GetOwner()->HasAuthority())
	{
		return ETalentTreeRequestResult::ServerRejected;
	}
	UServerSubsystem* ServerSubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UServerSubsystem>() : nullptr;
	if (!ServerSubsystem || !ServerSubsystem->IsPlayerReady(UserId) || !Component->bTalentTreeInitialized)
	{
		return ETalentTreeRequestResult::NotReady;
	}
	UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId);
	UInventorySubsystem* InventorySubsystem = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	UInventoryComponent* Inventory = Component->GetOwner()->GetComponentByClass<UInventoryComponent>();
	if (!SaveGame || !InventorySubsystem || !Inventory)
	{
		return ETalentTreeRequestResult::NotReady;
	}
	const UTalentTreeConfigDataAsset* ConfigAsset = GetTalentTreeConfigDataAsset();
	FString ConfigError;
	if (!ConfigAsset || !ConfigAsset->ValidateConfigTable(ConfigError))
	{
		UE_LOG(LogTemp, Error, TEXT("天赋树配置无效，拒绝服务器升级请求：%s"), *ConfigError);
		return ETalentTreeRequestResult::InvalidConfig;
	}

	FTalentTreeConfig Config;
	ETalentTreeRequestResult Failure = ETalentTreeRequestResult::InvalidConfig;
	if (!ResolveNextUpgrade(Component->ReplicatedPermissionPool, Node, Config, OutTargetLevel, Failure))
	{
		return Failure;
	}
	if (!HasUpgradeItems(Inventory, Config))
	{
		return ETalentTreeRequestResult::NeedItemMissing;
	}

	for (const TPair<FString, FTalentTreeTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		if (Pair.Value.Node == Node)
		{
			return ETalentTreeRequestResult::AlreadyProcessing;
		}
	}

	const FString TransactionId = FString::Printf(TEXT("TalentTree|%s|%s|%d|%s"),
		*RobotPlayerIdentity::MakeKey(UserId), *Node.ToString(), OutTargetLevel,
		*FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower));
	if (ActiveTransactions.Contains(TransactionId))
	{
		return ETalentTreeRequestResult::AlreadyProcessing;
	}

	FTalentTreeTransactionJournal Journal;
	Journal.TransactionId = TransactionId;
	Journal.Node = Node;
	Journal.RequestId = RequestId;
	Journal.TargetLevel = OutTargetLevel;
	if (!Config.ParseNeedItems(Journal.Costs))
	{
		return ETalentTreeRequestResult::InvalidConfig;
	}
	Journal.Phase = ETalentTreeTransactionPhase::Prepared;
	SaveGame->PendingTransactions.Add(TransactionId, Journal);
	ActiveTransactions.Add(TransactionId);

	const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, Node, OutTargetLevel, RequestId](const bool bPrepared)
		{
			UTalentTreeSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UTalentTreeSaveGame* CurrentSave = Subsystem->GetSaveGame<UTalentTreeSaveGame>(UserId);
			if (!bPrepared || !CurrentSave)
			{
				if (CurrentSave)
				{
					CurrentSave->PendingTransactions.Remove(TransactionId);
				}
				Subsystem->ActiveTransactions.Remove(TransactionId);
				Subsystem->NotifyClientResult(UserId, RequestId, Node, OutTargetLevel,
					ETalentTreeRequestResult::SaveFailed);
				return;
			}

			const FTalentTreeTransactionJournal* Journal = CurrentSave->PendingTransactions.Find(TransactionId);
			if (!Journal)
			{
				Subsystem->ActiveTransactions.Remove(TransactionId);
				return;
			}
			const int32 JournalRequestId = Journal->RequestId;
			const FGameplayTag JournalNode = Journal->Node;
			const int32 JournalTargetLevel = Journal->TargetLevel;
			TArray<FItemData> Changes;
			for (const FIdCount& Cost : Journal->Costs)
			{
				FItemData& Change = Changes.AddDefaulted_GetRef();
				Change.Slot = INDEX_NONE;
				Change.ItemId = Cost.Id;
				Change.Count = -Cost.Count;
				Change.Value = 0;
			}
			UInventorySubsystem* InventorySubsystem = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
			if (!InventorySubsystem || Changes.IsEmpty())
			{
				// 无道具消耗的等级仍然需要提交权限；直接进入完成阶段。
				CurrentSave->PendingTransactions.FindChecked(TransactionId).Phase =
					ETalentTreeTransactionPhase::InventoryCommitted;
				Subsystem->CompleteTransaction(UserId, TransactionId, FRobotWriteSaveCallback());
				return;
			}
			const TWeakObjectPtr<UTalentTreeSubsystem> InnerWeakThis(Subsystem);
			InventorySubsystem->ApplyInventoryBatchTransaction(UserId, TransactionId, Changes,
				[InnerWeakThis, UserId, TransactionId, JournalRequestId, JournalNode,
					JournalTargetLevel](const bool bInventoryCommitted)
			{
				UTalentTreeSubsystem* InnerSubsystem = InnerWeakThis.Get();
				if (!InnerSubsystem)
				{
					return;
				}
				UTalentTreeSaveGame* InnerSave = InnerSubsystem->GetSaveGame<UTalentTreeSaveGame>(UserId);
				if (!bInventoryCommitted)
				{
					if (InnerSave && InnerSave->PendingTransactions.Remove(TransactionId) > 0)
					{
						InnerSubsystem->Server_SaveSaveGame(UserId, InnerSave, FRobotWriteSaveCallback());
					}
					InnerSubsystem->ActiveTransactions.Remove(TransactionId);
					InnerSubsystem->NotifyClientResult(UserId, JournalRequestId, JournalNode,
						JournalTargetLevel, ETalentTreeRequestResult::SaveFailed);
					return;
				}
				if (!InnerSave || !InnerSave->PendingTransactions.Contains(TransactionId))
				{
					InnerSubsystem->ActiveTransactions.Remove(TransactionId);
					InnerSubsystem->NotifyClientResult(UserId, JournalRequestId, JournalNode,
						JournalTargetLevel, ETalentTreeRequestResult::SaveFailed);
					return;
				}
				InnerSave->PendingTransactions.FindChecked(TransactionId).Phase =
					ETalentTreeTransactionPhase::InventoryCommitted;
				const TWeakObjectPtr<UTalentTreeSubsystem> CompleteWeakThis(InnerSubsystem);
				InnerSubsystem->Server_SaveSaveGame(UserId, InnerSave,
					[CompleteWeakThis, UserId, TransactionId](const bool)
				{
					if (UTalentTreeSubsystem* CompleteSubsystem = CompleteWeakThis.Get())
					{
						// 即使中间阶段写入失败，背包存档中的事务收据也能让最终提交或下次登录恢复保持幂等。
						CompleteSubsystem->CompleteTransaction(UserId, TransactionId, FRobotWriteSaveCallback());
					}
				});
			});
		});

	return ETalentTreeRequestResult::Accepted;
}

void UTalentTreeSubsystem::CompleteTransaction(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const FRobotWriteSaveCallback& Callback)
{
	UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId);
	FTalentTreeTransactionJournal* Journal = SaveGame ? SaveGame->PendingTransactions.Find(TransactionId) : nullptr;
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	URobotTalentTreeComponent* Component = PlayerState ? PlayerState->GetTalentTreeComponent() : nullptr;
	if (!SaveGame || !Journal || !Component || Journal->Phase != ETalentTreeTransactionPhase::InventoryCommitted)
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}

	const FTalentTreeTransactionJournal JournalCopy = *Journal;
	const FRobotTalentPermissionPool OldPool = SaveGame->PermissionPool;
	const TMap<FGameplayTag, float> OldAttributes = SaveGame->XAttribute;
	SaveGame->PermissionPool.SetLevel(JournalCopy.Node, JournalCopy.TargetLevel);
	const URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent();
	if (!Component->Server_InitializeTalentTree(SaveGame->PermissionPool)
		|| !ASC || !ASC->GetTalentAttributeContainer())
	{
		SaveGame->PermissionPool = OldPool;
		SaveGame->XAttribute = OldAttributes;
		Component->Server_InitializeTalentTree(OldPool, &OldAttributes);
		ActiveTransactions.Remove(TransactionId);
		NotifyClientResult(UserId, JournalCopy.RequestId, JournalCopy.Node,
			JournalCopy.TargetLevel, ETalentTreeRequestResult::InvalidConfig);
		if (Callback) Callback(false);
		return;
	}
	SaveGame->XAttribute = ASC->GetTalentAttributeContainer()->GetCurrentAttribute();
	SaveGame->PendingTransactions.Remove(TransactionId);
	const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, TransactionId, JournalCopy, OldPool, OldAttributes, Callback](const bool bSaved)
		{
			UTalentTreeSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem)
			{
				return;
			}
			UTalentTreeSaveGame* CurrentSave = Subsystem->GetSaveGame<UTalentTreeSaveGame>(UserId);
			if (!bSaved || !CurrentSave)
			{
				if (CurrentSave)
				{
					CurrentSave->PermissionPool = OldPool;
					CurrentSave->XAttribute = OldAttributes;
					CurrentSave->PendingTransactions.Add(TransactionId, JournalCopy);
				}
				if (ARobotPlayerState* CurrentPlayerState = Subsystem->FindPlayerState(UserId))
				{
					if (URobotTalentTreeComponent* CurrentComponent = CurrentPlayerState->GetTalentTreeComponent())
					{
						CurrentComponent->Server_InitializeTalentTree(OldPool, &OldAttributes);
					}
				}
				Subsystem->ActiveTransactions.Remove(TransactionId);
				Subsystem->NotifyClientResult(UserId, JournalCopy.RequestId, JournalCopy.Node,
					JournalCopy.TargetLevel, ETalentTreeRequestResult::SaveFailed);
				if (Callback)
				{
					Callback(false);
				}
				return;
			}

			if (UInventorySubsystem* InventorySubsystem = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr)
			{
				InventorySubsystem->FinalizeInventoryTransaction(UserId, TransactionId,
					[WeakThis, UserId, TransactionId, JournalCopy, Callback](const bool)
					{
						if (UTalentTreeSubsystem* FinalSubsystem = WeakThis.Get())
						{
							FinalSubsystem->ActiveTransactions.Remove(TransactionId);
							FinalSubsystem->NotifyClientResult(UserId, JournalCopy.RequestId, JournalCopy.Node,
								JournalCopy.TargetLevel, ETalentTreeRequestResult::Completed);
						}
						if (Callback)
						{
							Callback(true);
						}
					});
			}
			else
			{
				Subsystem->ActiveTransactions.Remove(TransactionId);
				Subsystem->NotifyClientResult(UserId, JournalCopy.RequestId, JournalCopy.Node,
					JournalCopy.TargetLevel, ETalentTreeRequestResult::Completed);
			}
		});
}

void UTalentTreeSubsystem::RecoverPendingTransactions(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	RecoverNextTransaction(UserId, Callback);
}

void UTalentTreeSubsystem::RecoverNextTransaction(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId);
	if (!SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	TPair<FString, FTalentTreeTransactionJournal>* Pending = nullptr;
	for (TPair<FString, FTalentTreeTransactionJournal>& Pair : SaveGame->PendingTransactions)
	{
		Pending = &Pair;
		break;
	}
	if (!Pending)
	{
		if (Callback) Callback(true);
		return;
	}

	const FString TransactionId = Pending->Key;
	if (Pending->Value.Phase == ETalentTreeTransactionPhase::Prepared)
	{
		UInventorySubsystem* InventorySubsystem = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
		if (InventorySubsystem && InventorySubsystem->HasAppliedInventoryTransaction(UserId, TransactionId))
		{
			Pending->Value.Phase = ETalentTreeTransactionPhase::InventoryCommitted;
			const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
			Server_SaveSaveGame(UserId, SaveGame,
				[WeakThis, UserId, Callback](const bool bSaved)
				{
					if (UTalentTreeSubsystem* Subsystem = WeakThis.Get())
					{
						if (bSaved) Subsystem->RecoverNextTransaction(UserId, Callback);
						else if (Callback) Callback(false);
					}
				});
		}
		else
		{
			SaveGame->PendingTransactions.Remove(TransactionId);
			const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
			Server_SaveSaveGame(UserId, SaveGame,
				[WeakThis, UserId, Callback](const bool bSaved)
				{
					if (UTalentTreeSubsystem* Subsystem = WeakThis.Get())
					{
						if (bSaved) Subsystem->RecoverNextTransaction(UserId, Callback);
						else if (Callback) Callback(false);
					}
				});
		}
		return;
	}

	CompleteTransaction(UserId, TransactionId,
		[this, UserId, Callback](const bool bCompleted)
		{
			if (bCompleted)
			{
				RecoverNextTransaction(UserId, Callback);
			}
			else if (Callback)
			{
				Callback(false);
			}
		});
}

void UTalentTreeSubsystem::InitializePlayerComponent(const FUniqueNetIdRepl& UserId)
{
	if (UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId))
	{
		if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
		{
			if (URobotTalentTreeComponent* Component = PlayerState->GetTalentTreeComponent())
			{
				if (Component->Server_InitializeTalentTree(SaveGame->PermissionPool, &SaveGame->XAttribute))
				{
					if (const URobotAbilitySystemComponent* ASC = PlayerState->GetRobotAbilitySystemComponent())
					{
						if (const UTalentAttributeContainer* Attributes = ASC->GetTalentAttributeContainer())
						{
							// 内存中的存档快照同步到当前配置派生值；退出或下一次事务时持久化。
							SaveGame->XAttribute = Attributes->GetCurrentAttribute();
						}
					}
				}
			}
		}
	}
}

void UTalentTreeSubsystem::Server_PrepareDeathReset(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId);
	ARobotPlayerState* PlayerState = FindPlayerState(UserId);
	URobotTalentTreeComponent* Component = PlayerState ? PlayerState->GetTalentTreeComponent() : nullptr;
	if (!SaveGame || !PlayerState || !PlayerState->HasAuthority() || !Component)
	{
		if (Callback) Callback(false);
		return;
	}
	if (!SaveGame->PendingTransactions.IsEmpty())
	{
		const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
		RecoverPendingTransactions(UserId, [WeakThis, UserId, Callback](const bool bRecovered)
		{
			if (UTalentTreeSubsystem* Subsystem = WeakThis.Get(); Subsystem && bRecovered)
			{
				Subsystem->Server_PrepareDeathReset(UserId, Callback);
			}
			else if (Callback)
			{
				Callback(false);
			}
		});
		return;
	}
	if (!SaveGame->FinalizedDeathTransactionId.IsEmpty())
	{
		if (Callback) Callback(true);
		return;
	}
	if (SaveGame->bDeathResetPending)
	{
		if (!SaveGame->PendingDeathTransactionId.IsEmpty())
		{
			if (Callback) Callback(true);
			return;
		}
		// 旧存档没有死亡事务 ID；先补齐并持久化，之后所有重试才能精确关联同一个死亡箱。
		const FString MigratedTransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
		SaveGame->PendingDeathTransactionId = MigratedTransactionId;
		const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
		Server_SaveSaveGame(UserId, SaveGame,
			[WeakThis, UserId, MigratedTransactionId, Callback](const bool bSaved)
		{
			if (!bSaved)
			{
				if (UTalentTreeSubsystem* Subsystem = WeakThis.Get())
				{
					if (UTalentTreeSaveGame* CurrentSave = Subsystem->GetSaveGame<UTalentTreeSaveGame>(UserId);
						CurrentSave && CurrentSave->PendingDeathTransactionId == MigratedTransactionId)
					{
						CurrentSave->PendingDeathTransactionId.Reset();
					}
				}
			}
			if (Callback) Callback(bSaved);
		});
		return;
	}

	const FRobotTalentPermissionPool OriginalPool = SaveGame->PermissionPool;
	const TMap<FGameplayTag, float> OriginalAttributes = SaveGame->XAttribute;
	TMap<FString, int64> DroppedCounts;
	FRandomStream DropRandom(FMath::Rand());
	for (const FRobotTalentPermissionAttribute& Permission : OriginalPool.Attributes)
	{
		for (int32 Level = 0; Level <= Permission.Level; ++Level)
		{
			FTalentTreeConfig Config;
			TArray<FIdCount> Costs;
			if (!GetTalentConfigByNodeAndLevel(Permission.Node, Level, Config)
				|| !Config.ParseNeedItems(Costs))
			{
				continue;
			}
			const float Probability = FMath::Clamp(Config.TalentItemDropProbability, 0.0f, 1.0f);
			for (const FIdCount& Cost : Costs)
			{
				const int64 Dropped = RollTalentItemDropCount(Cost.Count, Probability, DropRandom);
				if (Dropped > 0 && Dropped <= MAX_int64 - DroppedCounts.FindRef(Cost.Id))
				{
					DroppedCounts.FindOrAdd(Cost.Id) += Dropped;
				}
			}
		}
	}

	SaveGame->PermissionPool = FRobotTalentPermissionPool();
	SaveGame->XAttribute.Reset();
	SaveGame->PendingDeathDropItems.Reset();
	SaveGame->PendingDeathTransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	int32 DropSlot = 0;
	for (const TPair<FString, int64>& Pair : DroppedCounts)
	{
		FItemData& Item = SaveGame->PendingDeathDropItems.AddDefaulted_GetRef();
		Item.Slot = DropSlot++;
		Item.ItemId = Pair.Key;
		Item.Count = Pair.Value;
	}
	SaveGame->bDeathResetPending = true;
	if (!Component->Server_InitializeTalentTree(SaveGame->PermissionPool, &SaveGame->XAttribute))
	{
		SaveGame->PermissionPool = OriginalPool;
		SaveGame->XAttribute = OriginalAttributes;
		SaveGame->PendingDeathDropItems.Reset();
		SaveGame->bDeathResetPending = false;
		SaveGame->PendingDeathTransactionId.Reset();
		if (Callback) Callback(false);
		return;
	}
	const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, OriginalPool, OriginalAttributes, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UTalentTreeSubsystem* Subsystem = WeakThis.Get())
			{
				if (UTalentTreeSaveGame* CurrentSave = Subsystem->GetSaveGame<UTalentTreeSaveGame>(UserId))
				{
					CurrentSave->PermissionPool = OriginalPool;
					CurrentSave->XAttribute = OriginalAttributes;
					CurrentSave->PendingDeathDropItems.Reset();
					CurrentSave->bDeathResetPending = false;
					CurrentSave->PendingDeathTransactionId.Reset();
				}
				Subsystem->InitializePlayerComponent(UserId);
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UTalentTreeSubsystem::GetPendingDeathDropItems(const FUniqueNetIdRepl& UserId,
	TArray<FItemData>& OutItems, FString& OutDeathTransactionId)
{
	OutItems.Reset();
	OutDeathTransactionId.Reset();
	if (const UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId);
		SaveGame && SaveGame->bDeathResetPending)
	{
		OutItems = SaveGame->PendingDeathDropItems;
		OutDeathTransactionId = SaveGame->PendingDeathTransactionId;
	}
	else if (SaveGame && !SaveGame->FinalizedDeathTransactionId.IsEmpty())
	{
		OutDeathTransactionId = SaveGame->FinalizedDeathTransactionId;
	}
}

void UTalentTreeSubsystem::FinalizeDeathReset(const FUniqueNetIdRepl& UserId,
	const FString& DeathTransactionId,
	const FRobotWriteSaveCallback& Callback)
{
	UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId);
	if (!SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	if (SaveGame->FinalizedDeathTransactionId == DeathTransactionId)
	{
		if (Callback) Callback(true);
		return;
	}
	if (!SaveGame->FinalizedDeathTransactionId.IsEmpty()
		|| (!SaveGame->bDeathResetPending && SaveGame->PendingDeathDropItems.IsEmpty()))
	{
		if (Callback) Callback(false);
		return;
	}
	if (SaveGame->PendingDeathTransactionId != DeathTransactionId)
	{
		if (Callback) Callback(false);
		return;
	}
	const bool bOriginalDeathResetPending = SaveGame->bDeathResetPending;
	const TArray<FItemData> OriginalPendingDropItems = SaveGame->PendingDeathDropItems;
	const FString OriginalDeathTransactionId = SaveGame->PendingDeathTransactionId;
	const FString OriginalFinalizedDeathTransactionId = SaveGame->FinalizedDeathTransactionId;
	SaveGame->PendingDeathDropItems.Reset();
	SaveGame->bDeathResetPending = false;
	SaveGame->PendingDeathTransactionId.Reset();
	SaveGame->FinalizedDeathTransactionId = DeathTransactionId;
	const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, bOriginalDeathResetPending, OriginalPendingDropItems,
			OriginalDeathTransactionId, OriginalFinalizedDeathTransactionId, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UTalentTreeSubsystem* Subsystem = WeakThis.Get())
			{
				if (UTalentTreeSaveGame* CurrentSave = Subsystem->GetSaveGame<UTalentTreeSaveGame>(UserId))
				{
					// 只有持久化确认后才能遗忘已进入死亡箱的抽样结果；失败时保留供下次幂等重试。
					CurrentSave->bDeathResetPending = bOriginalDeathResetPending;
					CurrentSave->PendingDeathDropItems = OriginalPendingDropItems;
					CurrentSave->PendingDeathTransactionId = OriginalDeathTransactionId;
					CurrentSave->FinalizedDeathTransactionId = OriginalFinalizedDeathTransactionId;
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UTalentTreeSubsystem::AcknowledgeDeathReset(const FUniqueNetIdRepl& UserId,
	const FString& DeathTransactionId, const FRobotWriteSaveCallback& Callback)
{
	UTalentTreeSaveGame* SaveGame = GetSaveGame<UTalentTreeSaveGame>(UserId);
	if (!SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	if (SaveGame->FinalizedDeathTransactionId.IsEmpty())
	{
		if (Callback) Callback(true);
		return;
	}
	if (SaveGame->FinalizedDeathTransactionId != DeathTransactionId)
	{
		if (Callback) Callback(false);
		return;
	}
	SaveGame->FinalizedDeathTransactionId.Reset();
	const TWeakObjectPtr<UTalentTreeSubsystem> WeakThis(this);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, UserId, DeathTransactionId, Callback](const bool bSaved)
	{
		if (!bSaved)
		{
			if (UTalentTreeSubsystem* Subsystem = WeakThis.Get())
			{
				if (UTalentTreeSaveGame* CurrentSave = Subsystem->GetSaveGame<UTalentTreeSaveGame>(UserId))
				{
					CurrentSave->FinalizedDeathTransactionId = DeathTransactionId;
				}
			}
		}
		if (Callback) Callback(bSaved);
	});
}

void UTalentTreeSubsystem::NotifyClientResult(const FUniqueNetIdRepl& UserId, const int32 RequestId,
	const FGameplayTag& Node, const int32 Level, const ETalentTreeRequestResult Result)
{
	if (RequestId <= 0)
	{
		return;
	}
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		if (URobotTalentTreeComponent* Component = PlayerState->GetTalentTreeComponent())
		{
			Component->Client_TalentTreeRequestResult(RequestId, Node, Level, Result);
		}
	}
}

void UTalentTreeSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(TalentTreeSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UTalentTreeSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UTalentTreeSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerPlayerReady.AddDynamic(this, &UTalentTreeSubsystem::OnServerPlayerReady);
}

void UTalentTreeSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded, UBaseSaveGame* InSaveGame)
	{
		if (!bSucceeded || !Cast<UTalentTreeSaveGame>(InSaveGame))
		{
			InitSaveGame(UserId);
		}
		Init(UserId);
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerLoad(UserId, TalentTreeSaveParticipant,
				GetSaveGame<UTalentTreeSaveGame>(UserId) != nullptr);
		}
	});
}

void UTalentTreeSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	ServerSaveGame(UserId, [this, UserId](const bool bSucceeded)
	{
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, TalentTreeSaveParticipant, bSucceeded);
		}
	});
}

void UTalentTreeSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (!bLoadSucceeded)
	{
		return;
	}
	RecoverPendingTransactions(UserId, [this, UserId](const bool bRecovered)
	{
		if (!bRecovered)
		{
			UE_LOG(LogTemp, Error, TEXT("天赋树事务恢复失败，保留存档事务等待下次恢复。UserId=%s"), *UserId.ToString());
		}
		InitializePlayerComponent(UserId);
	});
}


