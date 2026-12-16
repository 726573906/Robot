// Fill out your copyright notice in the Description page of Project Settings.


#include "BuildingComponent.h"
#include "Robot/Core/Player/RobotPlayerIdentity.h"

#include "BuildingManagerSubsystem.h"
#include "Robot/Core/Player/RobotPlayerComponentUtil.h"
#include "Robot/Core/Player/RobotPlayerController.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Core/System/RobotGameInstance.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "TimerManager.h"

namespace
{
	void NotifyBuildingPrompt(const UBuildingComponent* Component, const FName Code,
		const FText& Message, const ERobotPromptSeverity Severity = ERobotPromptSeverity::Error)
	{
		if (ARobotPlayerState* State = RobotPlayerComponentUtil::GetRobotPlayerState(Component))
		{
			if (ARobotPlayerController* Controller = State->GetRobotPlayerController())
			{
				Controller->NotifyClientPrompt(Code, Message, Severity);
			}
		}
	}
}


// Sets default values for this component's properties

UBuildingComponent::UBuildingComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Set this component to be initialized when the game starts, and to be ticked every frame.  You can turn these features
	// off to improve performance if you don't need them.
	PrimaryComponentTick.bCanEverTick = false;

	// ...
}


// Called when the game starts
void UBuildingComponent::BeginPlay()
{
	Super::BeginPlay();
	bClientBuildingRequestPending = false;
	bServerBuildingTransactionPending = false;
	ClientPendingRequestId.Reset();
	ServerPendingRequestId.Reset();
}

void UBuildingComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ClientRequestTimeoutHandle);
		World->GetTimerManager().ClearTimer(ServerRequestTimeoutHandle);
	}
	Super::EndPlay(EndPlayReason);
}


// Called every frame
void UBuildingComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// ...
}

void UBuildingComponent::Req_CreateBuilding(const FString& ItemId, const FTransform& Transform, FString ParentUniqueId)
{
	if (!RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		|| bClientBuildingRequestPending || !Client_CanCreateBuilding(ItemId, Transform, ParentUniqueId))
	{
		OnCreateBuildingFinished.Broadcast(ItemId, false);
		NotifyBuildingPrompt(this, TEXT("Building.CreateValidationFailed"),
			NSLOCTEXT("RobotPrompt", "BuildingCreateValidationFailed",
				"无法建造：放置位置、建筑物品、角色状态或待处理请求无效。"),
			ERobotPromptSeverity::Warning);
		return;
	}
	const FString RequestId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	bClientBuildingRequestPending = true;
	ClientPendingRequestId = RequestId;
	StartClientRequestTimeout(RequestId, ItemId, true);
	Req_CreateBuildingOnServer(RequestId, ItemId, Transform, ParentUniqueId);
}

bool UBuildingComponent::Client_CanCreateBuilding(const FString& ItemId, const FTransform& Transform,
	const FString& ParentUniqueId) const
{
	if (ItemId.IsEmpty() || !IsTransformAllowed(Transform))
	{
		return false;
	}
	const URobotGameInstance* GameInstance = GetGameInstance<URobotGameInstance>();
	const UBuildingManagerSubsystem* BuildingManagerSubsystem = GameInstance
		? GameInstance->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	return BuildingManagerSubsystem
		&& BuildingManagerSubsystem->Client_CheckPlacement(ItemId, Transform, ParentUniqueId);
}

bool UBuildingComponent::IsRequestRateLimited()
{
	if (!GetWorld())
	{
		return true;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bRateLimited = Now - LastBuildingRequestTime < MinBuildingRequestInterval;
	LastBuildingRequestTime = Now;
	return bRateLimited;
}

bool UBuildingComponent::IsRequestIdValid(const FString& RequestId)
{
	FGuid ParsedId;
	return RequestId.Len() <= 64 && FGuid::Parse(RequestId, ParsedId) && ParsedId.IsValid();
}

void UBuildingComponent::StartClientRequestTimeout(const FString& RequestId, const FString& OperationId,
	const bool bCreateRequest)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(ClientRequestTimeoutHandle);
	const TWeakObjectPtr<UBuildingComponent> WeakThis(this);
	World->GetTimerManager().SetTimer(ClientRequestTimeoutHandle, FTimerDelegate::CreateLambda(
		[WeakThis, RequestId, OperationId, bCreateRequest]()
		{
			UBuildingComponent* Component = WeakThis.Get();
			if (!Component || Component->ClientPendingRequestId != RequestId)
			{
				return;
			}
			Component->ClearClientRequest(RequestId);
			if (bCreateRequest)
			{
				Component->OnCreateBuildingFinished.Broadcast(OperationId, false);
			}
			else
			{
				Component->OnRemoveBuildingFinished.Broadcast(OperationId, false);
			}
			NotifyBuildingPrompt(Component, TEXT("Building.RequestTimeout"),
				NSLOCTEXT("RobotPrompt", "BuildingRequestTimeout", "建筑请求等待服务器响应超时，请重试。"));
		}), FMath::Max(5.0f, BuildingRequestTimeoutSeconds), false);
}

void UBuildingComponent::StartServerRequestTimeout(const FString& RequestId)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	World->GetTimerManager().ClearTimer(ServerRequestTimeoutHandle);
	const TWeakObjectPtr<UBuildingComponent> WeakThis(this);
	World->GetTimerManager().SetTimer(ServerRequestTimeoutHandle, FTimerDelegate::CreateLambda(
		[WeakThis, RequestId]()
		{
			if (UBuildingComponent* Component = WeakThis.Get())
			{
				Component->ClearServerRequest(RequestId);
			}
		}), FMath::Max(5.0f, BuildingRequestTimeoutSeconds), false);
}

void UBuildingComponent::ClearClientRequest(const FString& RequestId)
{
	if (ClientPendingRequestId != RequestId)
	{
		return;
	}
	bClientBuildingRequestPending = false;
	ClientPendingRequestId.Reset();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ClientRequestTimeoutHandle);
	}
}

void UBuildingComponent::ClearServerRequest(const FString& RequestId)
{
	if (ServerPendingRequestId != RequestId)
	{
		return;
	}
	bServerBuildingTransactionPending = false;
	ServerPendingRequestId.Reset();
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(ServerRequestTimeoutHandle);
	}
}

bool UBuildingComponent::IsLocationNearPlayer(const FVector& Location) const
{
	ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	const APawn* Pawn = PlayerState ? PlayerState->GetPawn() : nullptr;
	return Pawn && FVector::DistSquared(Pawn->GetActorLocation(), Location) <= FMath::Square(MaxBuildDistance);
}

bool UBuildingComponent::IsTransformAllowed(const FTransform& Transform) const
{
	const FVector Location = Transform.GetLocation();
	const FVector Scale = Transform.GetScale3D();
	return !Transform.ContainsNaN()
		&& FMath::IsFinite(Location.X) && FMath::IsFinite(Location.Y) && FMath::IsFinite(Location.Z)
		&& Transform.GetRotation().IsNormalized()
		&& Scale.Equals(FVector::OneVector, 0.01f);
}

bool UBuildingComponent::Server_CheckCreateBuilding(const FString& ItemId,
	const FTransform& Transform, const FString& ParentUniqueId, int64& OutChangeCount, int32& OutSlot,
	int32& OutItemValue)
{
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this);
	(void)ParentUniqueId;
	OutItemValue = 0;
	if (!UserId.IsValid() || ItemId.IsEmpty() || !IsTransformAllowed(Transform)
		|| !RobotPlayerComponentUtil::ServerCheckSlot(this, ItemId, -1, OutChangeCount, OutSlot)
		|| OutChangeCount != -1)
	{
		return false;
	}
	ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	UInventoryComponent* Inventory = PlayerState
		? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	TArray<FItemData> Items;
	if (Inventory) Inventory->Server_GetItems(Items);
	const FItemData* SourceItem = Items.FindByPredicate([OutSlot, &ItemId](const FItemData& Item)
	{
		return Item.Slot == OutSlot && Item.ItemId == ItemId && Item.Count > 0;
	});
	if (!SourceItem)
	{
		return false;
	}
	OutItemValue = SourceItem->Value;
	return true;
}

void UBuildingComponent::Req_RemoveBuilding(const FString& UniqueId)
{
	if (!RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		|| bClientBuildingRequestPending || UniqueId.IsEmpty())
	{
		OnRemoveBuildingFinished.Broadcast(UniqueId, false);
		OnRemoveBuildingRejected.Broadcast(UniqueId, ERobotRemoveBuildingFailureReason::InvalidRequest,
			GetRemoveBuildingFailureMessage(ERobotRemoveBuildingFailureReason::InvalidRequest));
		NotifyBuildingPrompt(this, TEXT("Building.RemoveValidationFailed"),
			GetRemoveBuildingFailureMessage(ERobotRemoveBuildingFailureReason::InvalidRequest),
			ERobotPromptSeverity::Warning);
		return;
	}
	const FString RequestId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	bClientBuildingRequestPending = true;
	ClientPendingRequestId = RequestId;
	StartClientRequestTimeout(RequestId, UniqueId, false);
	Req_RemoveBuildingOnServer(RequestId, UniqueId);
}

bool UBuildingComponent::Server_CheckRemoveBuilding(const FString& UniqueId,
	int64& OutChangeCount, int32& OutSlot, ERobotRemoveBuildingFailureReason& OutFailureReason)
{
	const FUniqueNetIdRepl UserId = RobotPlayerComponentUtil::GetServerUserId(this);
	OutFailureReason = ERobotRemoveBuildingFailureReason::InvalidRequest;
	if (!UserId.IsValid() || UniqueId.IsEmpty())
	{
		return false;
	}
	const URobotGameInstance* GameInstance = GetGameInstance<URobotGameInstance>();
	const UBuildingManagerSubsystem* BuildingManagerSubsystem = GameInstance ? GameInstance->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	const FString PlayerAccountId = RobotPlayerComponentUtil::GetServerPlayerAccountId(this);
	bool bStorageNotEmpty = false;
	bool bStorageBusy = false;
	bool bCraftingNotEmpty = false;
	bool bCraftingBusy = false;
	bool bFeatureBusy = false;
	if (!BuildingManagerSubsystem || PlayerAccountId.IsEmpty()
		|| !BuildingManagerSubsystem->CheckRemoveBuilding(UniqueId,
		PlayerAccountId, RobotPlayerIdentity::MakeKey(UserId), &bStorageNotEmpty, &bStorageBusy,
		&bCraftingNotEmpty, &bCraftingBusy, &bFeatureBusy))
	{
		OutFailureReason = bStorageNotEmpty ? ERobotRemoveBuildingFailureReason::StorageNotEmpty
			: bStorageBusy ? ERobotRemoveBuildingFailureReason::StorageBusy
			: bCraftingNotEmpty ? ERobotRemoveBuildingFailureReason::CraftingNotEmpty
			: bCraftingBusy ? ERobotRemoveBuildingFailureReason::CraftingBusy
			: bFeatureBusy ? ERobotRemoveBuildingFailureReason::FeatureBusy
			: ERobotRemoveBuildingFailureReason::InvalidRequest;
		return false;
	}
	FBuildingData BuildingData;
	int32 ItemValue = 0;
	const FString ItemId = BuildingManagerSubsystem->GetItemIdByUniqueId(UniqueId);
	FTransform BuildingTransform;
	if (ItemId.IsEmpty() || !BuildingManagerSubsystem->GetBuildingTransform(UniqueId, BuildingTransform)
		|| !BuildingManagerSubsystem->GetBuildingDataByUniqueId(UniqueId, BuildingData, ItemValue)
		|| !IsLocationNearPlayer(BuildingTransform.GetLocation()))
	{
		return false;
	}
	const ARobotPlayerState* PlayerState = RobotPlayerComponentUtil::GetRobotPlayerState(this);
	UInventoryComponent* Inventory = PlayerState
		? PlayerState->GetComponentByClass<UInventoryComponent>() : nullptr;
	const bool bCanReceive = Inventory
		&& Inventory->Server_CheckSlotForItem(ItemId, ItemValue, 1, OutChangeCount, OutSlot)
		&& OutChangeCount == 1;
	if (bCanReceive)
	{
		OutFailureReason = ERobotRemoveBuildingFailureReason::None;
	}
	return bCanReceive;
}

void UBuildingComponent::Client_RemoveBuildingFinished_Implementation(const FString& RequestId,
	const FString& UniqueId, const bool bSuccess, const ERobotRemoveBuildingFailureReason FailureReason)
{
	if (ClientPendingRequestId != RequestId)
	{
		return;
	}
	ClearClientRequest(RequestId);
	OnRemoveBuildingFinished.Broadcast(UniqueId, bSuccess);
	if (!bSuccess)
	{
		const FText Message = GetRemoveBuildingFailureMessage(FailureReason);
		OnRemoveBuildingRejected.Broadcast(UniqueId, FailureReason, Message);
		NotifyBuildingPrompt(this, TEXT("Building.RemoveFailed"), Message);
	}
}

FText UBuildingComponent::GetRemoveBuildingFailureMessage(const ERobotRemoveBuildingFailureReason FailureReason)
{
	switch (FailureReason)
	{
	case ERobotRemoveBuildingFailureReason::StorageNotEmpty:
		return NSLOCTEXT("RobotBuilding", "StorageNotEmpty", "箱子内还有道具，无法拆毁");
	case ERobotRemoveBuildingFailureReason::StorageBusy:
		return NSLOCTEXT("RobotBuilding", "StorageBusy", "箱子正在处理物品，暂时无法拆毁");
	case ERobotRemoveBuildingFailureReason::CraftingNotEmpty:
		return NSLOCTEXT("RobotBuilding", "CraftingNotEmpty", "合成容器内还有道具，无法拆毁");
	case ERobotRemoveBuildingFailureReason::CraftingBusy:
		return NSLOCTEXT("RobotBuilding", "CraftingBusy", "正在合成或处理物品，暂时无法拆毁");
	case ERobotRemoveBuildingFailureReason::FeatureBusy:
		return NSLOCTEXT("RobotBuilding", "FeatureBusy", "建筑仍有待领取产物，无法拆毁");
	default:
		return NSLOCTEXT("RobotBuilding", "RemoveRejected", "当前建筑无法拆毁");
	}
}

void UBuildingComponent::Req_RemoveBuildingOnServer_Implementation(const FString& RequestId, const FString& UniqueId)
{
	const FUniqueNetIdRepl AuthenticatedUserId = RobotPlayerComponentUtil::GetServerUserId(this);
	int64 OutChangeCount = 0;
	int32 OutSlot = 0;
	ERobotRemoveBuildingFailureReason FailureReason = ERobotRemoveBuildingFailureReason::InvalidRequest;
	const bool bCanStart = RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		&& IsRequestIdValid(RequestId) && !bServerBuildingTransactionPending
		&& AuthenticatedUserId.IsValid() && !IsRequestRateLimited()
		&& Server_CheckRemoveBuilding(UniqueId, OutChangeCount, OutSlot, FailureReason);
	if (!bCanStart)
	{
		Client_RemoveBuildingFinished(RequestId, UniqueId, false, FailureReason);
		return;
	}
	UBuildingManagerSubsystem* BuildingManagerSubsystem = GetGameInstance<URobotGameInstance>()
		? GetGameInstance<URobotGameInstance>()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!BuildingManagerSubsystem)
	{
		Client_RemoveBuildingFinished(RequestId, UniqueId, false,
			ERobotRemoveBuildingFailureReason::InvalidRequest);
		return;
	}
	bServerBuildingTransactionPending = true;
	ServerPendingRequestId = RequestId;
	StartServerRequestTimeout(RequestId);
	const TWeakObjectPtr<UBuildingComponent> WeakThis(this);
	BuildingManagerSubsystem->RemoveBuildingTransactional(AuthenticatedUserId, UniqueId, OutSlot,
		[WeakThis, RequestId, UniqueId](const bool bSucceeded)
		{
			if (UBuildingComponent* Component = WeakThis.Get())
			{
				Component->ClearServerRequest(RequestId);
				Component->Client_RemoveBuildingFinished(RequestId, UniqueId, bSucceeded,
					bSucceeded ? ERobotRemoveBuildingFailureReason::None
					: ERobotRemoveBuildingFailureReason::InvalidRequest);
			}
		});
}

void UBuildingComponent::Client_CreateBuildingFinished_Implementation(const FString& RequestId,
	const FString& Id, bool bSuccess)
{
	if (ClientPendingRequestId != RequestId)
	{
		return;
	}
	ClearClientRequest(RequestId);
	OnCreateBuildingFinished.Broadcast(Id, bSuccess);
	if (!bSuccess)
	{
		NotifyBuildingPrompt(this, TEXT("Building.CreateFailed"),
			NSLOCTEXT("RobotPrompt", "BuildingCreateFailed",
				"建造失败：位置、材料、距离或服务器存档状态已变化。"));
	}
}

void UBuildingComponent::Req_CreateBuildingOnServer_Implementation(const FString& RequestId, const FString& ItemId,
	const FTransform& Transform, const FString& ParentUniqueId)
{
	const FUniqueNetIdRepl AuthenticatedUserId = RobotPlayerComponentUtil::GetServerUserId(this);
	const FString PlayerAccountId = RobotPlayerComponentUtil::GetServerPlayerAccountId(this);
	int64 OutChangeCount = 0;
	int32 OutSlot = 0;
	int32 ItemValue = 0;
	const bool bCanStart = RobotPlayerComponentUtil::CanPerformGameplayActions(this)
		&& IsRequestIdValid(RequestId) && !bServerBuildingTransactionPending
		&& AuthenticatedUserId.IsValid() && !PlayerAccountId.IsEmpty() && !IsRequestRateLimited()
		&& IsLocationNearPlayer(Transform.GetLocation())
		&& Server_CheckCreateBuilding(ItemId, Transform, ParentUniqueId,
			OutChangeCount, OutSlot, ItemValue);
	if (!bCanStart)
	{
		Client_CreateBuildingFinished(RequestId, ItemId, false);
		return;
	}
	UBuildingManagerSubsystem* BuildingManagerSubsystem = GetGameInstance<URobotGameInstance>()
		? GetGameInstance<URobotGameInstance>()->GetSubsystem<UBuildingManagerSubsystem>() : nullptr;
	if (!BuildingManagerSubsystem)
	{
		Client_CreateBuildingFinished(RequestId, ItemId, false);
		return;
	}
	bServerBuildingTransactionPending = true;
	ServerPendingRequestId = RequestId;
	StartServerRequestTimeout(RequestId);
	const TWeakObjectPtr<UBuildingComponent> WeakThis(this);
	BuildingManagerSubsystem->CreateBuildingTransactional(AuthenticatedUserId, ItemId, Transform, ParentUniqueId,
		OutSlot, ItemValue, [WeakThis, RequestId, ItemId](const bool bSucceeded)
		{
			if (UBuildingComponent* Component = WeakThis.Get())
			{
				Component->ClearServerRequest(RequestId);
				Component->Client_CreateBuildingFinished(RequestId, ItemId, bSucceeded);
			}
		});
}
