// Fill out your copyright notice in the Description page of Project Settings.


#include "HarvestActorComponent.h"

#include "SaveGame/HarvestSaveGame.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Harvest/HarvestSubsystem.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Task/BaseTaskComponent.h"
#include "Robot/Modules/Task/TaskTypes.h"

namespace
{
	FText GetHarvestFailureMessage(const EHarvestResult Result)
	{
		switch (Result)
		{
		case EHarvestResult::Unauthorized:
			return NSLOCTEXT("RobotPrompt", "HarvestUnauthorized", "采集许可无效，请重新与资源点交互。 ");
		case EHarvestResult::GrantExpired:
			return NSLOCTEXT("RobotPrompt", "HarvestGrantExpired", "采集许可已过期，请重新开始采集。 ");
		case EHarvestResult::SourceInvalid:
			return NSLOCTEXT("RobotPrompt", "HarvestSourceInvalid", "资源点已失效或已被采集。 ");
		case EHarvestResult::TooFar:
			return NSLOCTEXT("RobotPrompt", "HarvestTooFar", "距离资源点过远，采集已取消。 ");
		case EHarvestResult::RateLimited:
			return NSLOCTEXT("RobotPrompt", "HarvestRateLimited", "采集请求过于频繁，请稍后再试。 ");
		case EHarvestResult::NotReady:
			return NSLOCTEXT("RobotPrompt", "HarvestNotReady", "采集尚未完成，请等待进度结束。 ");
		case EHarvestResult::InventoryFull:
			return NSLOCTEXT("RobotPrompt", "HarvestInventoryFull", "背包空间不足，无法领取采集物。 ");
		case EHarvestResult::ResourceRejected:
			return NSLOCTEXT("RobotPrompt", "HarvestResourceRejected", "资源点当前不可采集，请稍后重试。 ");
		case EHarvestResult::SaveFailed:
			return NSLOCTEXT("RobotPrompt", "HarvestSaveFailed", "采集事务保存失败，本次奖励未发放。 ");
		default:
			return NSLOCTEXT("RobotPrompt", "HarvestInvalidRequest", "采集请求无效，请重新与资源点交互。 ");
		}
	}

	void NotifyHarvestFailure(const UHarvestActorComponent* Component, const EHarvestResult Result)
	{
		if (Result == EHarvestResult::Success)
		{
			return;
		}
		if (ARobotPlayerState* State = RobotPlayerComponentUtil::GetRobotPlayerState(Component))
		{
			if (ARobotPlayerController* Controller = State->GetRobotPlayerController())
			{
				Controller->NotifyClientPrompt(TEXT("Harvest.Failed"), GetHarvestFailureMessage(Result),
					Result == EHarvestResult::NotReady ? ERobotPromptSeverity::Warning : ERobotPromptSeverity::Error);
			}
		}
	}
}

bool UHarvestActorComponent::Req_Harvest(FHarvestMessage Msg)
{
	if (!RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		|| Msg.Key.IsEmpty() || Msg.ResourceInstanceId.IsEmpty() || !GetWorld())
	{
		OnHarvestFinishedDetailed.Broadcast(EHarvestResult::InvalidRequest);
		NotifyHarvestFailure(this, EHarvestResult::InvalidRequest);
		return false;
	}

	const FString GrantKey = MakeGrantKey(Msg.Key, Msg.ResourceInstanceId);
	FClientHarvestGrant* Grant = ClientHarvestGrants.Find(GrantKey);
	const double Now = GetWorld()->GetTimeSeconds();
	if (!Grant || Grant->RemainingCount <= 0)
	{
		OnHarvestFinishedDetailed.Broadcast(EHarvestResult::Unauthorized);
		NotifyHarvestFailure(this, EHarvestResult::Unauthorized);
		return false;
	}
	if (Now > Grant->ExpiresAt)
	{
		ClientHarvestGrants.Remove(GrantKey);
		OnHarvestFinishedDetailed.Broadcast(EHarvestResult::GrantExpired);
		NotifyHarvestFailure(this, EHarvestResult::GrantExpired);
		return false;
	}
	if (Now < Grant->AvailableAt)
	{
		OnHarvestFinishedDetailed.Broadcast(EHarvestResult::NotReady);
		NotifyHarvestFailure(this, EHarvestResult::NotReady);
		return false;
	}
	if (Grant->ItemId.IsEmpty() || Grant->RewardCount <= 0)
	{
		OnHarvestFinishedDetailed.Broadcast(EHarvestResult::Unauthorized);
		NotifyHarvestFailure(this, EHarvestResult::Unauthorized);
		return false;
	}
	if ((!Msg.ItemId.IsEmpty() && Msg.ItemId != Grant->ItemId)
		|| (Msg.Count > 0 && Msg.Count != Grant->RewardCount))
	{
		OnHarvestFinishedDetailed.Broadcast(EHarvestResult::InvalidRequest);
		NotifyHarvestFailure(this, EHarvestResult::InvalidRequest);
		return false;
	}
	Msg.ItemId = Grant->ItemId;
	Msg.Count = Grant->RewardCount;
	{
		UInventoryComponent* Inventory = RobotPlayerComponentUtil::GetInventoryComponent(this);
		if (!Inventory || !Inventory->Client_CanReceiveItem(Msg.ItemId, 0, Msg.Count))
		{
			OnHarvestFinishedDetailed.Broadcast(EHarvestResult::InventoryFull);
			NotifyHarvestFailure(this, EHarvestResult::InventoryFull);
			return false;
		}
	}

	Req_HarvestOnServer(Msg);
	return true;
}

FString UHarvestActorComponent::MakeGrantKey(const FString& Key, const FString& ResourceInstanceId)
{
	return Key + TEXT("|") + ResourceInstanceId;
}

bool UHarvestActorComponent::Server_GrantHarvestFromSource(const FString& Key, AActor* SourceActor,
	const FString& ResourceInstanceId, const int32 GrantCount)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld() || !IsValid(SourceActor)
		|| Key.IsEmpty() || ResourceInstanceId.IsEmpty() || GrantCount <= 0 || !HarvestRewards.Contains(Key))
	{
		return false;
	}
	const FHarvestRewardConfig& Reward = HarvestRewards.FindChecked(Key);
	if (Reward.ItemId.IsEmpty() || Reward.Count <= 0 || Reward.Count > MaxRewardCount
		|| Reward.MaxUsesPerResource <= 0 || Reward.RespawnSeconds < 0
		|| !Server_CanConsumeResource(SourceActor, ResourceInstanceId, Key))
	{
		return false;
	}
	const FString GrantKey = MakeGrantKey(Key, ResourceInstanceId);
	FPendingHarvestGrant& Grant = PendingHarvestGrants.FindOrAdd(GrantKey);
	Grant.RemainingCount = FMath::Min(Reward.MaxUsesPerResource,
		Grant.RemainingCount + FMath::Min(GrantCount, Reward.MaxUsesPerResource));
	const double Now = GetWorld()->GetTimeSeconds();
	Grant.AvailableAt = Now + FMath::Max(0.0f, HarvestDurationSeconds);
	Grant.ExpiresAt = Grant.AvailableAt + FMath::Max(0.1f, HarvestGrantLifetime);
	Grant.SourceActor = SourceActor;
	Grant.ResourceInstanceId = ResourceInstanceId;
	FHarvestMessage GrantMessage;
	GrantMessage.Key = Key;
	GrantMessage.ResourceInstanceId = ResourceInstanceId;
	if (const FHarvestRewardConfig* RewardConfig = HarvestRewards.Find(Key))
	{
		GrantMessage.ItemId = RewardConfig->ItemId;
		GrantMessage.Count = RewardConfig->Count;
	}
	Client_HarvestGranted(GrantMessage, Grant.RemainingCount,
		HarvestDurationSeconds, HarvestGrantLifetime);
	return true;
}

EHarvestResult UHarvestActorComponent::CheckHarvest(const FHarvestMessage& Msg, FHarvestRewardConfig& OutReward)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !GetWorld() || Msg.Key.IsEmpty()
		|| Msg.ResourceInstanceId.IsEmpty())
	{
		return EHarvestResult::InvalidRequest;
	}
	const FHarvestRewardConfig* Reward = HarvestRewards.Find(Msg.Key);
	const FString GrantKey = MakeGrantKey(Msg.Key, Msg.ResourceInstanceId);
	FPendingHarvestGrant* Grant = PendingHarvestGrants.Find(GrantKey);
	if (!Reward || !Grant || Grant->RemainingCount <= 0 || Reward->ItemId.IsEmpty()
		|| Reward->Count <= 0 || Reward->Count > MaxRewardCount)
	{
		return EHarvestResult::Unauthorized;
	}
	if (GetWorld()->GetTimeSeconds() > Grant->ExpiresAt)
	{
		PendingHarvestGrants.Remove(GrantKey);
		return EHarvestResult::GrantExpired;
	}
	if (GetWorld()->GetTimeSeconds() < Grant->AvailableAt)
	{
		return EHarvestResult::NotReady;
	}
	AActor* SourceActor = Grant->SourceActor.Get();
	if (!IsValid(SourceActor) || Grant->ResourceInstanceId != Msg.ResourceInstanceId)
	{
		PendingHarvestGrants.Remove(GrantKey);
		return EHarvestResult::SourceInvalid;
	}
	const ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	const APawn* Pawn = PlayerState ? PlayerState->GetPawn() : nullptr;
	if (!Pawn || FVector::DistSquared(Pawn->GetActorLocation(), SourceActor->GetActorLocation())
		> FMath::Square(MaxHarvestDistance))
	{
		return EHarvestResult::TooFar;
	}
	if (const double* LastTime = LastHarvestTimes.Find(GrantKey))
	{
		if (GetWorld()->GetTimeSeconds() - *LastTime < MinHarvestInterval)
		{
			return EHarvestResult::RateLimited;
		}
	}
	if (!Server_CanConsumeResource(SourceActor, Msg.ResourceInstanceId, Msg.Key))
	{
		return EHarvestResult::ResourceRejected;
	}
	OutReward = *Reward;
	return EHarvestResult::Success;
}

void UHarvestActorComponent::Req_HarvestOnServer_Implementation(FHarvestMessage Msg)
{
	const FUniqueNetIdRepl AuthenticatedUserId = RobotPlayerComponentUtil::GetServerUserId(this);
	FHarvestRewardConfig Reward;
	int64 OutChangeCount = 0;
	int32 OutSlot = -1;
	EHarvestResult Result = AuthenticatedUserId.IsValid()
		&& RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		? CheckHarvest(Msg, Reward) : EHarvestResult::Unauthorized;
	if (Result == EHarvestResult::Success
		&& (!RobotPlayerComponentUtil::ServerCheckSlot(this, Reward.ItemId, Reward.Count,
			OutChangeCount, OutSlot)
			|| OutChangeCount != Reward.Count))
	{
		Result = EHarvestResult::InventoryFull;
	}
	FHarvestMessage ResultMessage = Msg;
	ResultMessage.ItemId = Reward.ItemId;
	ResultMessage.Count = Reward.Count;
	if (Result != EHarvestResult::Success)
	{
		Client_HarvestFinishedDetailed(ResultMessage, Result);
		return;
	}
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	UHarvestSubsystem* Harvest = GameInstance
		? GameInstance->GetSubsystem<UHarvestSubsystem>() : nullptr;
	FPendingHarvestGrant* Grant = PendingHarvestGrants.Find(
		MakeGrantKey(Msg.Key, Msg.ResourceInstanceId));
	if (!Harvest || !Grant)
	{
		Client_HarvestFinishedDetailed(ResultMessage, EHarvestResult::ResourceRejected);
		return;
	}
	const FString GrantKey = MakeGrantKey(Msg.Key, Msg.ResourceInstanceId);
	const TWeakObjectPtr<AActor> SourceActor = Grant->SourceActor;
	const int32 RewardValue = RobotPlayerComponentUtil::ServerGetTotalValue(this, Reward.ItemId);
	const TWeakObjectPtr<UHarvestActorComponent> WeakThis(this);
	Harvest->ConsumeResourceTransactional(AuthenticatedUserId, Msg.ResourceInstanceId, Msg.Key,
		Reward.MaxUsesPerResource, Reward.RespawnSeconds, Reward.ItemId, OutChangeCount,
		RewardValue, OutSlot,
		[WeakThis, Msg, ResultMessage, GrantKey, SourceActor, AuthenticatedUserId](const bool bSucceeded)
		{
			if (UHarvestActorComponent* Component = WeakThis.Get())
			{
				if (bSucceeded)
				{
					if (FPendingHarvestGrant* CurrentGrant = Component->PendingHarvestGrants.Find(GrantKey))
					{
						--CurrentGrant->RemainingCount;
						if (CurrentGrant->RemainingCount <= 0)
						{
							Component->PendingHarvestGrants.Remove(GrantKey);
						}
					}
					if (Component->GetWorld())
					{
						Component->LastHarvestTimes.FindOrAdd(GrantKey) =
							Component->GetWorld()->GetTimeSeconds();
					}
					Component->Server_OnResourceConsumed(SourceActor.Get(),
						Msg.ResourceInstanceId, Msg.Key);
					if (UWorld* World = Component->GetWorld())
					{
						if (UGameInstance* GameInstance = World->GetGameInstance())
						{
							if (UTaskSubsystem* Tasks = GameInstance->GetSubsystem<UTaskSubsystem>())
							{
								Tasks->Server_NotifyGameplayEvent(AuthenticatedUserId, RobotTaskEvents::Harvest, Msg.Key);
							}
						}
					}
				}
				Component->Client_HarvestFinishedDetailed(ResultMessage, bSucceeded
					? EHarvestResult::Success : EHarvestResult::SaveFailed);
			}
		});
}

void UHarvestActorComponent::Client_HarvestGranted_Implementation(FHarvestMessage Msg, const int32 GrantCount,
	const float DurationSeconds, const float LifetimeSeconds)
{
	if (!GetWorld() || Msg.Key.IsEmpty() || Msg.ResourceInstanceId.IsEmpty() || GrantCount <= 0)
	{
		return;
	}
	FClientHarvestGrant& Grant = ClientHarvestGrants.FindOrAdd(MakeGrantKey(Msg.Key, Msg.ResourceInstanceId));
	const double Now = GetWorld()->GetTimeSeconds();
	Grant.RemainingCount = FMath::Max(Grant.RemainingCount, GrantCount);
	Grant.AvailableAt = Now + FMath::Max(0.0f, DurationSeconds);
	Grant.ExpiresAt = Grant.AvailableAt + FMath::Max(0.1f, LifetimeSeconds);
	Grant.ItemId = Msg.ItemId;
	Grant.RewardCount = Msg.Count;
	OnHarvestGranted.Broadcast(Msg);
}

void UHarvestActorComponent::Client_HarvestFinishedDetailed_Implementation(FHarvestMessage Msg, EHarvestResult Result)
{
	if (Result == EHarvestResult::Success)
	{
		const FString GrantKey = MakeGrantKey(Msg.Key, Msg.ResourceInstanceId);
		if (FClientHarvestGrant* Grant = ClientHarvestGrants.Find(GrantKey))
		{
			--Grant->RemainingCount;
			if (Grant->RemainingCount <= 0) ClientHarvestGrants.Remove(GrantKey);
		}
	}
	if (Result == EHarvestResult::GrantExpired || Result == EHarvestResult::SourceInvalid
		|| Result == EHarvestResult::Unauthorized || Result == EHarvestResult::ResourceRejected)
	{
		ClientHarvestGrants.Remove(MakeGrantKey(Msg.Key, Msg.ResourceInstanceId));
	}
	UE_LOG(LogTemp, Verbose, TEXT("采集物品 %s %lld Result=%d"), *Msg.ItemId,
		Msg.Count, static_cast<int32>(Result));
	OnHarvestFinishedDetailed.Broadcast(Result);
	NotifyHarvestFailure(this, Result);
}

bool UHarvestActorComponent::Server_CanConsumeResource_Implementation(AActor* SourceActor,
	const FString& ResourceInstanceId, const FString& RewardKey)
{
	const FHarvestRewardConfig* Reward = HarvestRewards.Find(RewardKey);
	UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr;
	UHarvestSubsystem* Harvest = GameInstance
		? GameInstance->GetSubsystem<UHarvestSubsystem>() : nullptr;
	return Reward && Harvest && Harvest->CanConsumeResource(
		ResourceInstanceId, RewardKey, Reward->MaxUsesPerResource, Reward->RespawnSeconds);
}

void UHarvestActorComponent::Server_OnResourceConsumed_Implementation(AActor* SourceActor,
	const FString& ResourceInstanceId, const FString& RewardKey)
{
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}
	// 默认 C++ 路径使用 HarvestSubsystem 的持久化冷却/次数状态作为资源消费真相源。
	// 资源 Actor 的可见性、碰撞或特效可由专用资源组件覆盖该 NativeEvent；
	// 基类仍主动刷新复制，确保纯 C++ 资源对象有明确的服务端状态更新点。
	if (IsValid(SourceActor))
	{
		SourceActor->ForceNetUpdate();
	}
}
