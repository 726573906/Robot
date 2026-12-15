// Fill out your copyright notice in the Description page of Project Settings.


#include "ShopActorComponent.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"
#include "Robot/Modules/ShopNPC/Data/ShopConfigDataAsset.h"
#include "Cfgs/ShopConfig.h"
#include "Data/ShopItem.h"
#include "Data/ShopMessage.h"
#include "Robot/Core/DataAsset/DataAssetSubsystem.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/Login/ServerSubsystem.h"
#include "Robot/Modules/Items/InventorySubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/Items/Data/ItemType.h"
#include "Robot/Modules/ShopNPC/CurrencySubsystem.h"
#include "Robot/Modules/ShopNPC/CurrencyComponent.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"

namespace
{
	const FName ShopSaveParticipant(TEXT("Shop"));

	FText GetShopFailureMessage(const EShopPurchaseResult Result)
	{
		switch (Result)
		{
		case EShopPurchaseResult::Unauthorized:
			return NSLOCTEXT("RobotPrompt", "ShopUnauthorized", "商店授权已失效，请重新与商人交互。 ");
		case EShopPurchaseResult::SourceInvalid:
			return NSLOCTEXT("RobotPrompt", "ShopSourceInvalid", "商人已失效，请重新选择商店。 ");
		case EShopPurchaseResult::TooFar:
			return NSLOCTEXT("RobotPrompt", "ShopTooFar", "距离商人过远，购买已取消。 ");
		case EShopPurchaseResult::RateLimited:
			return NSLOCTEXT("RobotPrompt", "ShopRateLimited", "购买请求过于频繁，请稍后重试。 ");
		case EShopPurchaseResult::OutOfStock:
			return NSLOCTEXT("RobotPrompt", "ShopOutOfStock", "商品库存不足。 ");
		case EShopPurchaseResult::InventoryRejected:
			return NSLOCTEXT("RobotPrompt", "ShopInventoryRejected", "货币不足或背包无法接收该商品。 ");
		case EShopPurchaseResult::SaveFailed:
			return NSLOCTEXT("RobotPrompt", "ShopSaveFailed", "购买事务保存失败，本次交易未完成。 ");
		case EShopPurchaseResult::Busy:
			return NSLOCTEXT("RobotPrompt", "ShopBusy", "同一商品的交易正在处理中，请稍后重试。 ");
		default:
			return NSLOCTEXT("RobotPrompt", "ShopInvalidRequest", "购买请求无效，请重新选择商品。 ");
		}
	}

	void NotifyShopFailure(const UShopActorComponent* Component, const EShopPurchaseResult Result)
	{
		if (Result == EShopPurchaseResult::Success)
		{
			return;
		}
		if (ARobotPlayerState* State = RobotPlayerComponentUtil::GetRobotPlayerState(Component))
		{
			if (ARobotPlayerController* Controller = State->GetRobotPlayerController())
			{
				Controller->NotifyClientPrompt(TEXT("Shop.PurchaseFailed"), GetShopFailureMessage(Result),
					Result == EShopPurchaseResult::RateLimited ? ERobotPromptSeverity::Warning : ERobotPromptSeverity::Error);
			}
		}
	}

	bool IsValidMoneyItem(const UShopActorComponent* Component, const FString& ItemId)
	{
		if (ItemId.IsEmpty() || !Component || !Component->GetWorld() || !Component->GetWorld()->GetGameInstance())
		{
			return false;
		}
		UCurrencySubsystem* Currency = Component->GetWorld()->GetGameInstance()->GetSubsystem<UCurrencySubsystem>();
		return Currency && Currency->IsMoneyItem(ItemId);
	}
}

void UShopActorComponent::BeginPlay()
{
	Super::BeginPlay();
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		if (UShopSubsystem* ShopSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UShopSubsystem>())
		{
			ShopSubsystem->InitializeShopComponent(this);
		}
	}
}

void UShopActorComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(ThisClass, ReplicatedInventory, COND_OwnerOnly);
}

void UShopActorComponent::InitShopItems(const TMap<FString, int32>& NewInventory, const bool bRefreshDailyItems)
{
	if (bRefresh)
	{
		bRefresh = false;
		Inventory.Reset();
		ShopItems.Reset();
		if (const auto ShopConfigDataAsset = GetShopConfigDataAsset())
		{
			if (auto Shop = ShopConfigDataAsset->Shop)
			{
				for (auto& Key : Shop->GetRowNames())
				{
					if (const auto Cfg = Shop->FindRow<FShopConfig>(Key, ""))
					{
						if (!Cfg->NpcId.Equals(NPCId.ToString(), ESearchCase::CaseSensitive))
						{
							continue;
						}
						auto ShopItem = NewObject<UShopItem>(this);
						ShopItem->Init(*Cfg);
						ShopItems.Add(ShopItem);
						if (Cfg->Limit > 0)
						{
							const int32* SavedValue = NewInventory.Find(Cfg->Key);
							const int32 CurrentValue = bRefreshDailyItems && Cfg->bRefresh
								? Cfg->Limit : (SavedValue ? FMath::Clamp(*SavedValue, 0, Cfg->Limit) : Cfg->Limit);
							Inventory.Add(Cfg->Key, CurrentValue);
							ShopItem->SetInventory(CurrentValue);
						}
					}
				}
			}
		}
	}
	for (const auto& ShopItem : ShopItems)
	{
		if (ShopItem)
		{
			if (const int32* CurrentInventory = NewInventory.Find(ShopItem->Key))
			{
				ShopItem->SetInventory(*CurrentInventory);
			}
		}
	}
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		RebuildReplicatedInventory();
	}
}

void UShopActorComponent::OnRep_Inventory()
{
	TMap<FString, int32> NewInventory;
	for (const FReplicatedShopInventoryEntry& Entry : ReplicatedInventory)
	{
		if (!Entry.Key.IsEmpty()) NewInventory.Add(Entry.Key, Entry.Count);
	}
	Inventory = NewInventory;
	InitShopItems(NewInventory, false);
}

void UShopActorComponent::RebuildReplicatedInventory()
{
	ReplicatedInventory.Reset();
	TArray<FString> Keys;
	Inventory.GenerateKeyArray(Keys);
	Keys.Sort();
	for (const FString& Key : Keys)
	{
		FReplicatedShopInventoryEntry& Entry = ReplicatedInventory.AddDefaulted_GetRef();
		Entry.Key = Key;
		Entry.Count = Inventory.FindRef(Key);
	}
	if (AActor* OwnerActor = GetOwner()) OwnerActor->ForceNetUpdate();
}

bool UShopActorComponent::GetShopConfigByKey(const FString& Key, FShopConfig& OutConfig)
{
	if (Key.IsEmpty())
	{
		return false;
	}
	if (const UShopConfigDataAsset* ShopConfigDataAsset = GetShopConfigDataAsset())
	{
		if (const UDataTable* Shop = ShopConfigDataAsset->Shop)
		{
			if (const FShopConfig* Config = Shop->FindRow<FShopConfig>(FName(Key), __FUNCTION__))
			{
				OutConfig = *Config;
				return true;
			}
		}
	}
	return false;
}

bool UShopActorComponent::IsPurchaseRateLimited()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return true;
	}
	const double Now = World->GetTimeSeconds();
	const bool bRateLimited = Now - LastPurchaseRequestTime < MinPurchaseInterval;
	LastPurchaseRequestTime = Now;
	return bRateLimited;
}

void UShopActorComponent::Server_AuthorizeShopPurchaseFromSource(AActor* ShopActor, const float DurationSeconds)
{
	if (GetOwner() && GetOwner()->HasAuthority() && GetWorld() && IsValid(ShopActor))
	{
		AuthorizedShopActor = ShopActor;
		PurchaseAuthorizationExpiresAt = GetWorld()->GetTimeSeconds() + FMath::Clamp(DurationSeconds, 0.1f, 60.0f);
	}
}

void UShopActorComponent::Client_ShopAuthorized_Implementation(AActor* ShopActor, const float DurationSeconds)
{
	AuthorizedShopActor = ShopActor;
	if (GetWorld())
	{
		PurchaseAuthorizationExpiresAt = GetWorld()->GetTimeSeconds()
			+ FMath::Clamp(DurationSeconds, 0.1f, 60.0f);
	}
	OnShopAuthorized.Broadcast(ShopActor);
}

EShopPurchaseResult UShopActorComponent::CheckBuy(const FShopMessage& Message, FShopConfig& OutConfig)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld()
		|| !RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		|| Message.Count <= 0 || Message.Count > MaxPurchasePerRequest
		|| !GetShopConfigByKey(Message.Key, OutConfig) || OutConfig.ItemId.IsEmpty()
		|| OutConfig.Count <= 0
		|| (!OutConfig.UsesNumericCurrency() && !IsValidMoneyItem(this, OutConfig.Money)))
	{
		return EShopPurchaseResult::InvalidRequest;
	}
	if (IsPurchaseRateLimited())
	{
		return EShopPurchaseResult::RateLimited;
	}
	if (PurchaseAuthorizationExpiresAt <= 0.0 || GetWorld()->GetTimeSeconds() > PurchaseAuthorizationExpiresAt)
	{
		return EShopPurchaseResult::Unauthorized;
	}
	AActor* ShopActor = AuthorizedShopActor.Get();
	const ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	const APawn* Pawn = PlayerState ? PlayerState->GetPawn() : nullptr;
	if (!IsValid(ShopActor) || !Pawn)
	{
		return EShopPurchaseResult::SourceInvalid;
	}
	if (FVector::DistSquared(Pawn->GetActorLocation(), ShopActor->GetActorLocation())
		> FMath::Square(MaxShopDistance))
	{
		return EShopPurchaseResult::TooFar;
	}

	if (NPCId.IsNone() || !OutConfig.NpcId.Equals(NPCId.ToString(), ESearchCase::CaseSensitive))
	{
		return EShopPurchaseResult::Unauthorized;
	}
	if (Message.Count > MAX_int64 / static_cast<int64>(OutConfig.Count))
	{
		return EShopPurchaseResult::InvalidRequest;
	}
	const int64 CostCount = Message.Count * static_cast<int64>(OutConfig.Count);
	const UInventoryComponent* PlayerInventory = RobotPlayerComponentUtil::GetInventoryComponent(this);
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this);
	UCurrencySubsystem* CurrencySubsystem = GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
	const bool bCanPay = OutConfig.UsesNumericCurrency()
		? (CurrencySubsystem && CurrencySubsystem->HasCurrency(UserId, CostCount))
		: (PlayerInventory && PlayerInventory->Server_GetItemCount(OutConfig.Money) >= CostCount);
	if (!bCanPay)
	{
		return EShopPurchaseResult::InventoryRejected;
	}

	if (OutConfig.Limit > 0)
	{
		int32& CurrentInventory = Inventory.FindOrAdd(Message.Key, OutConfig.Limit);
		if (Message.Count > CurrentInventory)
		{
			return EShopPurchaseResult::OutOfStock;
		}
	}
	return EShopPurchaseResult::Success;
}

void UShopActorComponent::Req_Buy(FShopMessage Msg)
{
	EShopPurchaseResult Result = EShopPurchaseResult::Success;
	FShopConfig Config;
	if (!RobotPlayerComponentUtil::CanPerformGameplayActions(this) || !GetWorld()
		|| Msg.Key.IsEmpty() || Msg.Count <= 0 || Msg.Count > MaxPurchasePerRequest
		|| !GetShopConfigByKey(Msg.Key, Config) || Config.Count <= 0 || Config.ItemId.IsEmpty()
		|| (!Config.UsesNumericCurrency() && !IsValidMoneyItem(this, Config.Money)))
	{
		Result = EShopPurchaseResult::InvalidRequest;
	}
	else if (!AuthorizedShopActor.IsValid() || PurchaseAuthorizationExpiresAt <= GetWorld()->GetTimeSeconds())
	{
		Result = EShopPurchaseResult::Unauthorized;
	}
	else if (Config.Limit > 0 && Msg.Count > Inventory.FindRef(Msg.Key))
	{
		Result = EShopPurchaseResult::OutOfStock;
	}
	else
	{
		const int64 Cost = Msg.Count > MAX_int64 / static_cast<int64>(Config.Count)
			? MAX_int64 : Msg.Count * static_cast<int64>(Config.Count);
		// 奖励空间由服务器在扣除费用后校验；费用可能释放出可用槽位，客户端不能提前误拒绝。
		const UInventoryComponent* PlayerInventory = RobotPlayerComponentUtil::GetInventoryComponent(this);
		const ARobotPlayerState* LocalPlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
		const UCurrencyComponent* CurrencyComponent = LocalPlayerState
			? LocalPlayerState->GetCurrencyComponent() : nullptr;
		const bool bCanPay = Config.UsesNumericCurrency()
			? (CurrencyComponent && CurrencyComponent->GetCurrency() >= Cost)
			: (PlayerInventory && PlayerInventory->Server_GetItemCount(Config.Money) >= Cost);
		if (!bCanPay)
		{
			Result = EShopPurchaseResult::InventoryRejected;
		}
	}
	if (Result != EShopPurchaseResult::Success)
	{
		OnShopPurchaseFinished.Broadcast(Result);
		NotifyShopFailure(this, Result);
		return;
	}
	Req_BuyOnServer(Msg);
}

void UShopActorComponent::Req_BuyOnServer_Implementation(FShopMessage Msg)
{
	const FUniqueNetIdRepl AuthenticatedUserId = RobotPlayerComponentUtil::GetServerUserId(this);
	FShopConfig ShopConfig;
	EShopPurchaseResult Result = AuthenticatedUserId.IsValid()
		? CheckBuy(Msg, ShopConfig) : EShopPurchaseResult::Unauthorized;
	if (Result != EShopPurchaseResult::Success)
	{
		Client_BuyFinishedDetailed(Msg, Result);
		return;
	}
	UShopSubsystem* ShopSubsystem = GetWorld()->GetGameInstance()->GetSubsystem<UShopSubsystem>();
	if (!ShopSubsystem)
	{
		Client_BuyFinishedDetailed(Msg, EShopPurchaseResult::SaveFailed);
		return;
	}
	const TWeakObjectPtr<UShopActorComponent> WeakThis(this);
	ShopSubsystem->PurchaseTransactional(this, AuthenticatedUserId, Msg, ShopConfig,
		[WeakThis, Msg](const bool bSucceeded)
		{
			if (UShopActorComponent* Component = WeakThis.Get())
			{
				Component->Client_BuyFinishedDetailed(Msg, bSucceeded
					? EShopPurchaseResult::Success : EShopPurchaseResult::SaveFailed);
			}
		});
}

void UShopActorComponent::Client_BuyFinishedDetailed_Implementation(FShopMessage Message,
	const EShopPurchaseResult Result)
{
	UE_LOG(LogTemp, Verbose, TEXT("商品购买 %s %lld Result=%d"), *Message.Key,
		Message.Count, static_cast<int32>(Result));
	OnShopPurchaseFinished.Broadcast(Result);
	NotifyShopFailure(this, Result);
}

bool UShopActorComponent::GetNPCConfig(FNPCConfig& NPCConfig)
{
	if (NPCId.IsValid())
	{
		if (const auto DataAsset = GetShopConfigDataAsset())
		{
			if (const auto NPC = DataAsset->NPC)
			{
				if (const auto Cfg = NPC->FindRow<FNPCConfig>(NPCId, ""))
				{
					NPCConfig = *Cfg;
					return true;
				}
			}
		}
	}
	return false;
}

CONFIG_DATA_ASSET(UShopActorComponent, ShopConfigDataAsset, UShopConfigDataAsset::GetShopConfigDataAssetName())

void UShopSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UCurrencySubsystem>();
	BindServer(Collection);
}

void UShopSubsystem::Deinitialize()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(PendingLoadTimer);
	}
	PendingLoadUsers.Empty();
	ActivePurchaseTransactions.Empty();
	Super::Deinitialize();
}

FString UShopSubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Player_Shop);
}

TSubclassOf<UBaseSaveGame> UShopSubsystem::GetSaveGameClass()
{
	return UShopSaveGame::StaticClass();
}

FString UShopSubsystem::MakeInventoryKey(const FName NPCId, const FString& ShopKey)
{
	return NPCId.ToString() + TEXT("|") + ShopKey;
}

int32 UShopSubsystem::GetUtcDayKey()
{
	const FDateTime Now = FDateTime::UtcNow();
	return Now.GetYear() * 1000 + Now.GetDayOfYear();
}

ARobotPlayerState* UShopSubsystem::FindPlayerState(const FUniqueNetIdRepl& UserId) const
{
	if (!UserId.IsValid() || !GetWorld() || !GetWorld()->GetGameState())
	{
		return nullptr;
	}
	for (APlayerState* PlayerState : GetWorld()->GetGameState()->PlayerArray)
	{
		ARobotPlayerState* RobotPlayerState = Cast<ARobotPlayerState>(PlayerState);
		if (RobotPlayerState && RobotPlayerIdentity::Matches(RobotPlayerState->GetUniqueId(), UserId))
		{
			return RobotPlayerState;
		}
	}
	return nullptr;
}

void UShopSubsystem::Init(const FUniqueNetIdRepl& UserId)
{
	UShopSaveGame* SaveGame = GetSaveGame<UShopSaveGame>(UserId);
	if (!SaveGame)
	{
		return;
	}
	const int32 Today = GetUtcDayKey();
	if (SaveGame->LastRefreshDay != Today)
	{
		SaveGame->LastRefreshDay = Today;
		DailyRefreshUsers.Add(RobotPlayerIdentity::MakeKey(UserId));
		ServerSaveGame(UserId);
	}
	if (ARobotPlayerState* PlayerState = FindPlayerState(UserId))
	{
		TInlineComponentArray<UShopActorComponent*> Components(PlayerState);
		for (UShopActorComponent* Component : Components)
		{
			InitializeShopComponent(Component);
		}
	}
}

void UShopSubsystem::InitializeShopComponent(UShopActorComponent* Component)
{
	ARobotPlayerState* PlayerState = Component ? Cast<ARobotPlayerState>(Component->GetOwner()) : nullptr;
	if (!PlayerState || !PlayerState->HasAuthority() || !PlayerState->GetUniqueId().IsValid())
	{
		return;
	}
	UShopSaveGame* SaveGame = GetSaveGame<UShopSaveGame>(PlayerState->GetUniqueId());
	if (!SaveGame)
	{
		return;
	}
	TMap<FString, int32> ComponentInventory;
	const FString Prefix = Component->NPCId.ToString() + TEXT("|");
	for (const TPair<FString, int32>& Pair : SaveGame->InventoryByShopKey)
	{
		if (Pair.Key.StartsWith(Prefix))
		{
			ComponentInventory.Add(Pair.Key.RightChop(Prefix.Len()), Pair.Value);
		}
	}
	const FString UserKey = RobotPlayerIdentity::MakeKey(PlayerState->GetUniqueId());
	const FString RefreshKey = UserKey + TEXT("|") + Component->NPCId.ToString();
	const bool bRefreshDailyItems = DailyRefreshUsers.Contains(UserKey) && !RefreshedDailyShopKeys.Contains(RefreshKey);
	if (bRefreshDailyItems)
	{
		RefreshedDailyShopKeys.Add(RefreshKey);
	}
	Component->InitShopItems(ComponentInventory, bRefreshDailyItems);
	for (const TPair<FString, int32>& Pair : Component->Inventory)
	{
		SaveGame->SetInventory(MakeInventoryKey(Component->NPCId, Pair.Key), Pair.Value);
	}
}

void UShopSubsystem::PurchaseTransactional(UShopActorComponent* Component, const FUniqueNetIdRepl& UserId,
	const FShopMessage& Message, const FShopConfig& Config, const FRobotWriteSaveCallback& Callback)
{
	UShopSaveGame* SaveGame = GetSaveGame<UShopSaveGame>(UserId);
	if (!Component || !UserId.IsValid() || !SaveGame || Message.Key.IsEmpty() || Message.Count <= 0
		|| Config.Count <= 0 || Message.Count > MAX_int64 / static_cast<int64>(Config.Count))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	for (const TPair<FString, FShopPurchaseJournal>& Pair : SaveGame->PendingPurchases)
	{
		if (Pair.Value.NPCId == Component->NPCId
			&& Pair.Value.ShopKey.Equals(Message.Key, ESearchCase::CaseSensitive))
		{
			if (Callback)
			{
				Callback(false);
			}
			return;
		}
	}

	// 数值货币购买只处理本次在线请求：先再次确认余额，奖励成功入包后再扣款。
	// 该路径不写 PendingPurchases，也不会在玩家重新登录时恢复发放奖励。
	if (Config.UsesNumericCurrency())
	{
		UInventorySubsystem* InventorySubsystem = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
		UCurrencySubsystem* CurrencySubsystem = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
		const int64 CurrencyCost = Message.Count * static_cast<int64>(Config.Count);
		const FString ActiveKey = FString::Printf(TEXT("CurrencyPurchase|%s|%s|%s"),
			*RobotPlayerIdentity::MakeKey(UserId), *Component->NPCId.ToString(), *Message.Key);
		if (!InventorySubsystem || !CurrencySubsystem || !CurrencySubsystem->HasCurrency(UserId, CurrencyCost)
			|| ActivePurchaseTransactions.Contains(ActiveKey))
		{
			if (Callback) Callback(false);
			return;
		}

		const FString TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
		const TArray<FItemData> OriginalItems = InventorySubsystem->GetItemDatas(UserId);
		const int32 NewInventory = Config.Limit > 0
			? FMath::Max(0, Component->Inventory.FindRef(Message.Key) - static_cast<int32>(Message.Count)) : INDEX_NONE;
		FItemData RewardChange;
		RewardChange.ItemId = Config.ItemId;
		RewardChange.Count = Message.Count;
		RewardChange.Value = RobotPlayerComponentUtil::ServerGetTotalValue(Component, Config.ItemId);
		TArray<FItemData> RewardChanges;
		RewardChanges.Add(RewardChange);
		ActivePurchaseTransactions.Add(ActiveKey);

		const TWeakObjectPtr<UShopSubsystem> WeakThis(this);
		const TWeakObjectPtr<UShopActorComponent> WeakComponent(Component);
		InventorySubsystem->ApplyInventoryBatchTransaction(UserId, TransactionId, RewardChanges,
			[WeakThis, WeakComponent, UserId, TransactionId, ActiveKey, CurrencyCost, OriginalItems,
				NewInventory, Message, Callback](const bool bRewardSaved)
		{
			UShopSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem || !bRewardSaved)
			{
				if (Subsystem) Subsystem->ActivePurchaseTransactions.Remove(ActiveKey);
				if (Callback) Callback(false);
				return;
			}

			UCurrencySubsystem* Currency = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr;
			UInventorySubsystem* Inventory = Subsystem->GetGameInstance()
				? Subsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
			if (!Currency || !Inventory)
			{
				Subsystem->ActivePurchaseTransactions.Remove(ActiveKey);
				if (Callback) Callback(false);
				return;
			}

			// ApplyCurrencyTransaction 会在真正扣款时再次校验余额，防止等待入包期间余额发生变化。
			Currency->ApplyCurrencyTransaction(UserId, TransactionId, -CurrencyCost,
				[WeakThis, WeakComponent, UserId, TransactionId, ActiveKey, OriginalItems,
					NewInventory, Message, Callback](const bool bCurrencySaved)
			{
				UShopSubsystem* CurrentSubsystem = WeakThis.Get();
				UInventorySubsystem* CurrentInventory = CurrentSubsystem && CurrentSubsystem->GetGameInstance()
					? CurrentSubsystem->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
				if (!CurrentSubsystem || !CurrentInventory)
				{
					if (CurrentSubsystem) CurrentSubsystem->ActivePurchaseTransactions.Remove(ActiveKey);
					if (Callback) Callback(false);
					return;
				}
				if (!bCurrencySaved)
				{
					// 在线请求内扣款失败时撤销刚发放的奖励；此补偿不用于崩溃恢复。
					CurrentInventory->RollbackInventoryBatchTransaction(UserId, TransactionId, OriginalItems,
						[WeakThis, ActiveKey, TransactionId, Callback](const bool bRolledBack)
					{
						if (UShopSubsystem* Inner = WeakThis.Get())
						{
							if (bRolledBack)
							{
								Inner->ActivePurchaseTransactions.Remove(ActiveKey);
							}
							else
							{
								// 奖励仍在背包中，保留购买锁避免重复购买，并交由回执恢复处理。
								UE_LOG(LogTemp, Error,
									TEXT("商店购买奖励撤销未完成，保留购买锁等待恢复。TransactionId=%s"),
									*TransactionId);
							}
						}
						if (Callback) Callback(false);
					});
					return;
				}

				if (UShopSaveGame* CurrentSave = CurrentSubsystem->GetSaveGame<UShopSaveGame>(UserId))
				{
					if (NewInventory >= 0)
					{
						CurrentSave->SetInventory(MakeInventoryKey(
							WeakComponent.IsValid() ? WeakComponent->NPCId : NAME_None, Message.Key), NewInventory);
					}
					CurrentSubsystem->Server_SaveSaveGame(UserId, CurrentSave, FRobotWriteSaveCallback());
				}

				if (UCurrencySubsystem* CurrentCurrency = CurrentSubsystem->GetGameInstance()
					? CurrentSubsystem->GetGameInstance()->GetSubsystem<UCurrencySubsystem>() : nullptr)
				{
					CurrentCurrency->FinalizeCurrencyTransaction(UserId, TransactionId);
				}
				CurrentInventory->FinalizeInventoryTransaction(UserId, TransactionId);
				CurrentSubsystem->ActivePurchaseTransactions.Remove(ActiveKey);
				if (NewInventory >= 0)
				{
					if (UShopActorComponent* CurrentComponent = WeakComponent.Get())
					{
						CurrentComponent->Inventory.Add(Message.Key, NewInventory);
						CurrentComponent->RebuildReplicatedInventory();
						for (UShopItem* ShopItem : CurrentComponent->ShopItems)
						{
							if (ShopItem && ShopItem->Key == Message.Key)
							{
								ShopItem->SetInventory(NewInventory);
								break;
							}
						}
					}
				}
				if (Callback) Callback(true);
			});
		});
		return;
	}

	FShopPurchaseJournal Journal;
	Journal.TransactionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Journal.NPCId = Component->NPCId;
	Journal.ShopKey = Message.Key;
	Journal.bCostIsCurrency = Config.UsesNumericCurrency();
	Journal.CostItemId = Journal.bCostIsCurrency ? FString() : Config.Money;
	Journal.CostCount = Journal.bCostIsCurrency ? 0 : Message.Count * static_cast<int64>(Config.Count);
	Journal.CurrencyCost = Journal.bCostIsCurrency ? Message.Count * static_cast<int64>(Config.Count) : 0;
	Journal.RewardItemId = Config.ItemId;
	Journal.RewardCount = Message.Count;
	Journal.RewardValue = RobotPlayerComponentUtil::ServerGetTotalValue(Component, Config.ItemId);
	Journal.NewInventory = Config.Limit > 0
		? FMath::Max(0, Component->Inventory.FindRef(Message.Key) - static_cast<int32>(Message.Count)) : INDEX_NONE;
	SaveGame->PendingPurchases.Add(Journal.TransactionId, Journal);
	ActivePurchaseTransactions.Add(Journal.TransactionId);

	const FString TransactionId = Journal.TransactionId;
	const int32 NewInventory = Journal.NewInventory;
	const TWeakObjectPtr<UShopSubsystem> WeakThis(this);
	const TWeakObjectPtr<UShopActorComponent> WeakComponent(Component);
	Server_SaveSaveGame(UserId, SaveGame,
		[WeakThis, WeakComponent, UserId, TransactionId, NewInventory, Message, Callback](const bool bPrepared)
		{
			UShopSubsystem* Subsystem = WeakThis.Get();
			if (!Subsystem || !bPrepared)
			{
				if (Subsystem)
				{
					Subsystem->ActivePurchaseTransactions.Remove(TransactionId);
					if (UShopSaveGame* CurrentSave = Subsystem->GetSaveGame<UShopSaveGame>(UserId))
					{
						CurrentSave->PendingPurchases.Remove(TransactionId);
					}
				}
				if (Callback)
				{
					Callback(false);
				}
				return;
			}
			Subsystem->ProcessPurchase(UserId, TransactionId,
				[WeakComponent, NewInventory, Message, Callback](const bool bSucceeded)
				{
					if (bSucceeded && NewInventory >= 0)
					{
						if (UShopActorComponent* CurrentComponent = WeakComponent.Get())
						{
							CurrentComponent->Inventory.Add(Message.Key, NewInventory);
							CurrentComponent->RebuildReplicatedInventory();
							for (UShopItem* ShopItem : CurrentComponent->ShopItems)
							{
								if (ShopItem && ShopItem->Key == Message.Key)
								{
									ShopItem->SetInventory(NewInventory);
									break;
								}
							}
						}
					}
					if (Callback)
					{
						Callback(bSucceeded);
					}
				});
		});
}

void UShopSubsystem::RecoverPendingPurchases(const FUniqueNetIdRepl& UserId,
	const FRobotWriteSaveCallback& Callback)
{
	UShopSaveGame* SaveGame = GetSaveGame<UShopSaveGame>(UserId);
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	if (!SaveGame || !InventorySubsystem || !InventorySubsystem->IsInventoryLoaded(UserId))
	{
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	FString NextTransactionId;
	bool bDiscardedCurrencyPurchase = false;
	for (auto It = SaveGame->PendingPurchases.CreateIterator(); It; ++It)
	{
		if (It.Value().bCostIsCurrency)
		{
			ActivePurchaseTransactions.Remove(It.Key());
			It.RemoveCurrent();
			bDiscardedCurrencyPurchase = true;
			continue;
		}
		if (NextTransactionId.IsEmpty() && !ActivePurchaseTransactions.Contains(It.Key()))
		{
			NextTransactionId = It.Key();
		}
	}
	if (bDiscardedCurrencyPurchase)
	{
		const TWeakObjectPtr<UShopSubsystem> WeakThis(this);
		Server_SaveSaveGame(UserId, SaveGame, [WeakThis, UserId, Callback](const bool bSaved)
		{
			if (UShopSubsystem* Subsystem = WeakThis.Get(); Subsystem && bSaved)
			{
				Subsystem->RecoverPendingPurchases(UserId, Callback);
			}
			else if (Callback)
			{
				Callback(false);
			}
		});
		return;
	}
	if (NextTransactionId.IsEmpty())
	{
		if (Callback)
		{
			Callback(true);
		}
		return;
	}
	ActivePurchaseTransactions.Add(NextTransactionId);
	const TWeakObjectPtr<UShopSubsystem> WeakThis(this);
	ProcessPurchase(UserId, NextTransactionId, [WeakThis, UserId, Callback](const bool bSucceeded)
	{
		if (UShopSubsystem* Subsystem = WeakThis.Get())
		{
			if (bSucceeded)
			{
				Subsystem->RecoverPendingPurchases(UserId, Callback);
			}
			else if (Callback)
			{
				Callback(false);
			}
		}
	});
}

void UShopSubsystem::ProcessPurchase(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const FRobotWriteSaveCallback& Callback)
{
	UShopSaveGame* SaveGame = GetSaveGame<UShopSaveGame>(UserId);
	FShopPurchaseJournal* Journal = SaveGame ? SaveGame->PendingPurchases.Find(TransactionId) : nullptr;
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UCurrencySubsystem* CurrencySubsystem = GetGameInstance()->GetSubsystem<UCurrencySubsystem>();
	if (!Journal || !InventorySubsystem || (Journal->bCostIsCurrency && !CurrencySubsystem))
	{
		ActivePurchaseTransactions.Remove(TransactionId);
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	if (Journal->Phase == EShopPurchasePhase::InventoryCommitted)
	{
		FinishPurchase(UserId, TransactionId, Callback);
		return;
	}

	// 货币道具购买沿用既有的背包交换事务。
	if (!Journal->bCostIsCurrency)
	{
		const TWeakObjectPtr<UShopSubsystem> WeakThis(this);
		InventorySubsystem->ApplyInventoryExchangeTransaction(UserId, TransactionId,
			Journal->CostItemId, Journal->CostCount, Journal->RewardItemId, Journal->RewardCount,
			Journal->RewardValue,
			[WeakThis, UserId, TransactionId, Callback](const bool bInventorySaved)
		{
			UShopSubsystem* Subsystem = WeakThis.Get();
			UShopSaveGame* CurrentSave = Subsystem ? Subsystem->GetSaveGame<UShopSaveGame>(UserId) : nullptr;
			FShopPurchaseJournal* CurrentJournal = CurrentSave
				? CurrentSave->PendingPurchases.Find(TransactionId) : nullptr;
			if (!Subsystem || !CurrentSave || !CurrentJournal)
			{
				if (Callback) Callback(false);
				return;
			}
			if (!bInventorySaved)
			{
				CurrentSave->PendingPurchases.Remove(TransactionId);
				Subsystem->ActivePurchaseTransactions.Remove(TransactionId);
				Subsystem->Server_SaveSaveGame(UserId, CurrentSave, [Callback](const bool)
				{
					if (Callback) Callback(false);
				});
				return;
			}
			if (CurrentJournal->NewInventory >= 0)
			{
				CurrentSave->SetInventory(MakeInventoryKey(CurrentJournal->NPCId, CurrentJournal->ShopKey),
					CurrentJournal->NewInventory);
			}
			CurrentJournal->Phase = EShopPurchasePhase::InventoryCommitted;
			Subsystem->Server_SaveSaveGame(UserId, CurrentSave,
				[WeakThis, UserId, TransactionId, Callback](const bool bShopSaved)
				{
					if (UShopSubsystem* InnerSubsystem = WeakThis.Get())
					{
						if (bShopSaved) InnerSubsystem->FinishPurchase(UserId, TransactionId, Callback);
						else
						{
							InnerSubsystem->ActivePurchaseTransactions.Remove(TransactionId);
							if (Callback) Callback(false);
						}
					}
				});
		});
		return;
	}

	// 数值货币购买不允许通过日志恢复或补发奖励；旧日志只做废弃清理。
	SaveGame->PendingPurchases.Remove(TransactionId);
	ActivePurchaseTransactions.Remove(TransactionId);
	Server_SaveSaveGame(UserId, SaveGame, [Callback](const bool)
	{
		if (Callback) Callback(false);
	});
}

void UShopSubsystem::FinishPurchase(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
	const FRobotWriteSaveCallback& Callback)
{
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UCurrencySubsystem* CurrencySubsystem = GetGameInstance()->GetSubsystem<UCurrencySubsystem>();
	if (!InventorySubsystem || !CurrencySubsystem)
	{
		ActivePurchaseTransactions.Remove(TransactionId);
		if (Callback)
		{
			Callback(false);
		}
		return;
	}
	const TWeakObjectPtr<UShopSubsystem> WeakThis(this);
	const auto FinalizeInventory = [WeakThis, InventorySubsystem, UserId, TransactionId, Callback]()
	{
		InventorySubsystem->FinalizeInventoryTransaction(UserId, TransactionId,
			[WeakThis, UserId, TransactionId, Callback](const bool bReceiptCleared)
		{
			UShopSubsystem* Subsystem = WeakThis.Get();
			UShopSaveGame* SaveGame = Subsystem ? Subsystem->GetSaveGame<UShopSaveGame>(UserId) : nullptr;
			if (!Subsystem || !SaveGame || !bReceiptCleared)
			{
				if (Subsystem)
				{
					Subsystem->ActivePurchaseTransactions.Remove(TransactionId);
				}
				if (Callback)
				{
					Callback(false);
				}
				return;
			}
			SaveGame->PendingPurchases.Remove(TransactionId);
			Subsystem->Server_SaveSaveGame(UserId, SaveGame,
				[WeakThis, TransactionId, Callback](const bool bJournalCleared)
				{
					if (UShopSubsystem* InnerSubsystem = WeakThis.Get())
					{
						InnerSubsystem->ActivePurchaseTransactions.Remove(TransactionId);
					}
					if (!bJournalCleared)
					{
						UE_LOG(LogTemp, Warning, TEXT("商店事务已提交，但清理日志保存失败，将在下次登录恢复。TransactionId=%s"),
							*TransactionId);
					}
					if (Callback)
					{
						Callback(true);
					}
				});
		});
	};
	if (UShopSaveGame* SaveGame = GetSaveGame<UShopSaveGame>(UserId))
	{
		if (const FShopPurchaseJournal* Journal = SaveGame->PendingPurchases.Find(TransactionId);
			Journal && Journal->bCostIsCurrency)
		{
			if (UCurrencySubsystem* Currency = GetGameInstance()->GetSubsystem<UCurrencySubsystem>())
			{
				Currency->FinalizeCurrencyTransaction(UserId, TransactionId,
					[FinalizeInventory](const bool bCurrencyReceiptCleared)
					{
						if (bCurrencyReceiptCleared) FinalizeInventory();
					});
				return;
			}
		}
	}
	FinalizeInventory();
}

void UShopSubsystem::BindServer(FSubsystemCollectionBase& Collection)
{
	UServerSubsystem* ServerSubsystem = Collection.InitializeDependency<UServerSubsystem>();
	ServerSubsystem->RegisterSaveParticipant(ShopSaveParticipant);
	ServerSubsystem->OnServerStartGame.AddDynamic(this, &UShopSubsystem::OnServerStartGame);
	ServerSubsystem->OnServerQuitGame.AddDynamic(this, &UShopSubsystem::OnServerQuitGame);
	ServerSubsystem->OnServerPlayerReady.AddDynamic(this, &UShopSubsystem::OnServerPlayerReady);
}

void UShopSubsystem::OnServerStartGame(const FUniqueNetIdRepl& UserId)
{
	Server_LoadSaveGame(UserId, [this, UserId](const bool bSucceeded, UBaseSaveGame* SaveGame)
	{
		if (!bSucceeded || !Cast<UShopSaveGame>(SaveGame))
		{
			InitSaveGame(UserId);
		}
		PendingLoadUsers.Add(RobotPlayerIdentity::MakeKey(UserId), UserId);
		TryCompletePendingLoads();
	});
}

void UShopSubsystem::TryCompletePendingLoads()
{
	UInventorySubsystem* InventorySubsystem = GetGameInstance()->GetSubsystem<UInventorySubsystem>();
	UCurrencySubsystem* CurrencySubsystem = GetGameInstance()->GetSubsystem<UCurrencySubsystem>();
	if (!InventorySubsystem || !CurrencySubsystem)
	{
		return;
	}
	TArray<FUniqueNetIdRepl> ReadyUsers;
	for (const TPair<FString, FUniqueNetIdRepl>& Pair : PendingLoadUsers)
	{
		if (InventorySubsystem->IsInventoryLoaded(Pair.Value)
			&& CurrencySubsystem->IsCurrencyLoaded(Pair.Value))
		{
			ReadyUsers.Add(Pair.Value);
		}
	}
	for (const FUniqueNetIdRepl& UserId : ReadyUsers)
	{
		PendingLoadUsers.Remove(RobotPlayerIdentity::MakeKey(UserId));
		const TWeakObjectPtr<UShopSubsystem> WeakThis(this);
		RecoverPendingPurchases(UserId, [WeakThis, UserId](const bool bRecovered)
		{
			if (UShopSubsystem* Subsystem = WeakThis.Get())
			{
				if (bRecovered)
				{
					Subsystem->Init(UserId);
				}
				if (UServerSubsystem* ServerSubsystem = Subsystem->GetGameInstance()->GetSubsystem<UServerSubsystem>())
				{
					ServerSubsystem->CompletePlayerLoad(UserId, ShopSaveParticipant,
						bRecovered && Subsystem->GetSaveGame<UShopSaveGame>(UserId) != nullptr);
				}
			}
		});
	}
	if (PendingLoadUsers.IsEmpty())
	{
		if (UWorld* World = GetWorld())
		{
			World->GetTimerManager().ClearTimer(PendingLoadTimer);
		}
	}
	else if (UWorld* World = GetWorld(); World && !World->GetTimerManager().IsTimerActive(PendingLoadTimer))
	{
		World->GetTimerManager().SetTimer(PendingLoadTimer, this,
			&UShopSubsystem::TryCompletePendingLoads, 0.05f, true);
	}
}

void UShopSubsystem::OnServerQuitGame(const FUniqueNetIdRepl& UserId)
{
	ServerSaveGame(UserId, [this, UserId](const bool bSucceeded)
	{
		const FString UserKey = RobotPlayerIdentity::MakeKey(UserId);
		DailyRefreshUsers.Remove(UserKey);
		for (auto It = RefreshedDailyShopKeys.CreateIterator(); It; ++It)
		{
			if (It->StartsWith(UserKey + TEXT("|")))
			{
				It.RemoveCurrent();
			}
		}
		if (UServerSubsystem* ServerSubsystem = GetGameInstance()->GetSubsystem<UServerSubsystem>())
		{
			ServerSubsystem->CompletePlayerSave(UserId, ShopSaveParticipant, bSucceeded);
		}
	});
}

void UShopSubsystem::OnServerPlayerReady(const FUniqueNetIdRepl& UserId, const bool bLoadSucceeded)
{
	if (bLoadSucceeded)
	{
		Init(UserId);
	}
}
