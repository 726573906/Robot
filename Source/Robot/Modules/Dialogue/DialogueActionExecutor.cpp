#include "DialogueActionExecutor.h"

#include "Misc/SecureHash.h"
#include "Robot/Core/Player/RobotPlayerState.h"
#include "Robot/Modules/Items/Data/ItemConfigDataAsset.h"
#include "Robot/Modules/Items/Data/ItemData.h"
#include "Robot/Modules/Items/InventoryComponent.h"
#include "Robot/Modules/Items/InventorySubsystem.h"

void UDialogueActionExecutor::Execute(ARobotPlayerState* PlayerState, const FName DialogueId,
	const TArray<FResolvedDialogueAction>& Actions, const TSet<FString>& AlreadyExecuted,
	const FDialogueActionExecutionCallback& Callback) const
{
	if (!PlayerState || DialogueId.IsNone() || !PlayerState->HasAuthority())
	{
		if (Callback) Callback(false, FString(), TArray<FString>());
		return;
	}
	UInventoryComponent* Inventory = PlayerState->GetComponentByClass<UInventoryComponent>();
	UInventorySubsystem* InventorySubsystem = PlayerState->GetGameInstance()
		? PlayerState->GetGameInstance()->GetSubsystem<UInventorySubsystem>() : nullptr;
	UItemConfigDataAsset* ItemConfigDataAsset = InventorySubsystem
		? InventorySubsystem->GetItemConfigDataAsset() : nullptr;

	TMap<FString, int64> Deltas;
	TMap<FString, int64> RunningItemCounts;
	TArray<FString> ExecutedKeys;
	TSet<FString> PendingKeys;
	TSet<FString> ValidatedItemIds;
	FString TransactionSource;
	for (const FResolvedDialogueAction& Resolved : Actions)
	{
		const FDialogueItemAction& Action = Resolved.Action;
		if (AlreadyExecuted.Contains(Resolved.ExecutionKey)) continue;
		if (Resolved.ExecutionKey.IsEmpty() || PendingKeys.Contains(Resolved.ExecutionKey)
			|| Action.ActionId.IsNone()
			|| Action.ItemId.IsEmpty() || Action.Count <= 0 || !Inventory || !InventorySubsystem
			|| !ItemConfigDataAsset)
		{
			if (Callback) Callback(false, FString(), TArray<FString>());
			return;
		}
		if (!ValidatedItemIds.Contains(Action.ItemId))
		{
			FItemConfig ItemConfig;
			if (!ItemConfigDataAsset->GetItemConfigByItemId(Action.ItemId, ItemConfig))
			{
				if (Callback) Callback(false, FString(), TArray<FString>());
				return;
			}
			ValidatedItemIds.Add(Action.ItemId);
		}
		int64 SignedCount = 0;
		switch (Action.Type)
		{
		case EDialogueItemActionType::GiveItem:
			SignedCount = Action.Count;
			break;
		case EDialogueItemActionType::TakeItem:
			SignedCount = -Action.Count;
			break;
		default:
			if (Callback) Callback(false, FString(), TArray<FString>());
			return;
		}
		int64& RunningCount = RunningItemCounts.FindOrAdd(Action.ItemId,
			Inventory->Server_GetItemCount(Action.ItemId));
		if ((SignedCount > 0 && RunningCount > MAX_int64 - SignedCount)
			|| (SignedCount < 0 && RunningCount < -SignedCount))
		{
			if (Callback) Callback(false, FString(), TArray<FString>());
			return;
		}
		RunningCount += SignedCount;
		int64& Delta = Deltas.FindOrAdd(Action.ItemId);
		if ((SignedCount > 0 && Delta > MAX_int64 - SignedCount)
			|| (SignedCount < 0 && Delta < MIN_int64 - SignedCount))
		{
			if (Callback) Callback(false, FString(), TArray<FString>());
			return;
		}
		Delta += SignedCount;
		ExecutedKeys.Add(Resolved.ExecutionKey);
		PendingKeys.Add(Resolved.ExecutionKey);
		TransactionSource += Resolved.ExecutionKey;
		TransactionSource += TEXT("|");
	}

	if (ExecutedKeys.IsEmpty())
	{
		if (Callback) Callback(true, FString(), ExecutedKeys);
		return;
	}

	if (!Inventory || !InventorySubsystem || !PlayerState->GetUniqueId().IsValid())
	{
		if (Callback) Callback(false, FString(), TArray<FString>());
		return;
	}

	TArray<FItemData> Changes;
	TArray<FString> ChangedItemIds;
	Deltas.GetKeys(ChangedItemIds);
	ChangedItemIds.Sort();
	const auto AppendChanges = [&Changes, &ChangedItemIds, &Deltas, InventorySubsystem](const bool bTakeItems)
	{
		for (const FString& ItemId : ChangedItemIds)
		{
			const int64 Delta = Deltas.FindRef(ItemId);
			if (Delta == 0 || (Delta < 0) != bTakeItems) continue;
			FItemData& Change = Changes.AddDefaulted_GetRef();
			Change.Slot = INDEX_NONE;
			Change.ItemId = ItemId;
			Change.Count = Delta;
			Change.Value = InventorySubsystem->GetTotalValue(ItemId);
		}
	};
	// 先扣除再发放，保证“提交道具换奖励”在背包已满时能释放并复用槽位。
	AppendChanges(true);
	AppendChanges(false);
	if (Changes.IsEmpty())
	{
		if (Callback) Callback(true, FString(), ExecutedKeys);
		return;
	}

	const FString TransactionId = FString::Printf(TEXT("Dialogue|%s|%s"),
		*DialogueId.ToString(), *FMD5::HashAnsiString(*TransactionSource));
	InventorySubsystem->ApplyInventoryBatchTransaction(PlayerState->GetUniqueId(), TransactionId, Changes,
		[Callback, TransactionId, ExecutedKeys](const bool bSucceeded)
		{
			if (Callback) Callback(bSucceeded, TransactionId,
				bSucceeded ? ExecutedKeys : TArray<FString>());
		});
}

