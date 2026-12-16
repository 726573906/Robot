
#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/BaseSaveGame.h"
#include "Robot/Modules/Items//Data/ItemData.h"
#include "ItemSaveGame.generated.h"

/** 单个事务施加过的背包按槽位增量。 */
USTRUCT()
struct FAppliedInventoryDelta
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FItemData> Changes;
};

/** 消耗恢复道具后等待目标玩家运行态存档提交的跨存档日志。 */
USTRUCT()
struct FRecoveryItemTransactionJournal
{
	GENERATED_BODY()
	UPROPERTY()
	FString TransactionId;
	UPROPERTY()
	FUniqueNetIdRepl TargetUserId;
	UPROPERTY()
	TArray<FItemData> OriginalItems;
};

/**
 * 
 */
UCLASS()
class ROBOT_API UItemSaveGame : public UBaseSaveGame
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FItemData> ItemDatas;
	UPROPERTY()
	int32 PendingDeathDropId = INDEX_NONE;
	UPROPERTY()
	bool bPendingDeathDropUsesWorldSave = false;
	UPROPERTY()
	FString PendingManualReviveTransactionId;
	UPROPERTY()
	TArray<FItemData> PendingManualReviveOriginalItems;
	UPROPERTY()
	TSet<FString> AppliedStorageTransfers;
	UPROPERTY()
	TMap<FString, int64> AppliedTransactionUnixSeconds;
	/** 本存档累计应用过的背包事务序号，只增不减，用于判断回滚快照是否过期。 */
	UPROPERTY()
	int64 LastAppliedTransactionSequence = 0;
	/** 事务 ID 到应用序号的映射；回执移除时删除，但累计序号保留。 */
	UPROPERTY()
	TMap<FString, int64> AppliedTransactionSequences;
	/** 每个在途事务实际施加的按槽位增量，用于只撤销该事务自己的改动。 */
	UPROPERTY()
	TMap<FString, FAppliedInventoryDelta> AppliedTransactionDeltas;
	/** 事务请求签名，用于拒绝同一事务 ID 携带不同参数。 */
	UPROPERTY()
	TMap<FString, FString> AppliedTransactionSignatures;
	UPROPERTY()
	TMap<FString, FRecoveryItemTransactionJournal> PendingRecoveryItemTransactions;

public:
	virtual bool ValidateSaveData() const override;

	/** 计算两份背包快照之间可逆的按槽位增量；物品属性变化会拆成“整槽移除 + 整槽加入”两条变更。 */
	static TArray<FItemData> ComputeSlotDelta(const TArray<FItemData>& Before,
		const TArray<FItemData>& After)
	{
		TSet<int32> Slots;
		for (const FItemData& Item : Before)
		{
			Slots.Add(Item.Slot);
		}
		for (const FItemData& Item : After)
		{
			Slots.Add(Item.Slot);
		}
		TArray<int32> SortedSlots = Slots.Array();
		SortedSlots.Sort();

		TArray<FItemData> Delta;
		for (const int32 Slot : SortedSlots)
		{
			const FItemData* BeforeItem = Before.FindByPredicate([Slot](const FItemData& Item)
			{
				return Item.Slot == Slot;
			});
			const FItemData* AfterItem = After.FindByPredicate([Slot](const FItemData& Item)
			{
				return Item.Slot == Slot;
			});
			// 同一物品实例只记录数量差，撤销时可与其他事务在同槽上的增减叠加。
			const bool bSameInstance = BeforeItem && AfterItem
				&& BeforeItem->ItemId.Equals(AfterItem->ItemId, ESearchCase::CaseSensitive)
				&& BeforeItem->Value == AfterItem->Value
				&& BeforeItem->AttributeValues.OrderIndependentCompareEqual(AfterItem->AttributeValues);
			if (bSameInstance)
			{
				const int64 Diff = AfterItem->Count - BeforeItem->Count;
				if (Diff == 0 || Diff == MIN_int64)
				{
					continue;
				}
				FItemData Change = *AfterItem;
				Change.Slot = Slot;
				Change.Count = Diff;
				Delta.Add(Change);
				continue;
			}
			// 物品 ID / Value / 属性发生变化时必须整槽替换，否则逆增量无法还原旧实例。
			// 先移除再取负；撤销时会先移除新实例再加入旧实例。
			if (BeforeItem && BeforeItem->Count > 0)
			{
				FItemData Change = *BeforeItem;
				Change.Slot = Slot;
				Change.Count = -BeforeItem->Count;
				Delta.Add(Change);
			}
			if (AfterItem && AfterItem->Count > 0)
			{
				FItemData Change = *AfterItem;
				Change.Slot = Slot;
				Delta.Add(Change);
			}
		}
		return Delta;
	}

	TArray<FItemData> GetItemDatas()
	{
		return ItemDatas;
	}

	void SetItemDatas(const TArray<FItemData>& InItemDatas)
	{
		ItemDatas = InItemDatas;
	}

	int32 GetPendingDeathDropId() const
	{
		return PendingDeathDropId;
	}

	void SetPendingDeathDropId(const int32 InId)
	{
		PendingDeathDropId = InId;
		bPendingDeathDropUsesWorldSave = false;
	}

	void SetPendingDeathDrop(const int32 InId, const bool bUsesWorldSave)
	{
		PendingDeathDropId = InId;
		bPendingDeathDropUsesWorldSave = InId != INDEX_NONE && bUsesWorldSave;
	}

	void ClearPendingDeathDrop()
	{
		PendingDeathDropId = INDEX_NONE;
		bPendingDeathDropUsesWorldSave = false;
	}

	bool GetPendingDeathDropUsesWorldSave() const
	{
		return PendingDeathDropId != INDEX_NONE && bPendingDeathDropUsesWorldSave;
	}

	const FString& GetPendingManualReviveTransactionId() const
	{
		return PendingManualReviveTransactionId;
	}

	void BeginPendingManualReviveTransaction(const FString& TransactionId,
		const TArray<FItemData>& OriginalItems)
	{
		PendingManualReviveTransactionId = TransactionId;
		PendingManualReviveOriginalItems = OriginalItems;
	}

	void ClearPendingManualReviveTransaction()
	{
		PendingManualReviveTransactionId.Reset();
		PendingManualReviveOriginalItems.Reset();
	}

	const TArray<FItemData>& GetPendingManualReviveOriginalItems() const
	{
		return PendingManualReviveOriginalItems;
	}

	bool HasAppliedStorageTransfer(const FString& TransferId) const
	{
		return !TransferId.IsEmpty() && AppliedStorageTransfers.Contains(TransferId);
	}

	int64 GetLastAppliedTransactionSequence() const
	{
		return LastAppliedTransactionSequence;
	}

	void AddAppliedStorageTransfer(const FString& TransferId,
		const TArray<FItemData>& AppliedDelta = TArray<FItemData>(), const FString& Signature = FString())
	{
		if (!TransferId.IsEmpty())
		{
			AppliedStorageTransfers.Add(TransferId);
			AppliedTransactionUnixSeconds.Add(TransferId, FDateTime::UtcNow().ToUnixTimestamp());
			AppliedTransactionSequences.Add(TransferId, ++LastAppliedTransactionSequence);
			FAppliedInventoryDelta Entry;
			Entry.Changes = AppliedDelta;
			AppliedTransactionDeltas.Add(TransferId, Entry);
			if (!Signature.IsEmpty())
			{
				AppliedTransactionSignatures.Add(TransferId, Signature);
			}
		}
	}

	void RemoveAppliedStorageTransfer(const FString& TransferId)
	{
		AppliedStorageTransfers.Remove(TransferId);
		AppliedTransactionUnixSeconds.Remove(TransferId);
		AppliedTransactionSequences.Remove(TransferId);
		AppliedTransactionDeltas.Remove(TransferId);
		AppliedTransactionSignatures.Remove(TransferId);
	}

	bool GetAppliedTransactionSignature(const FString& TransferId, FString& OutSignature) const
	{
		if (const FString* Signature = AppliedTransactionSignatures.Find(TransferId))
		{
			OutSignature = *Signature;
			return true;
		}
		return false;
	}

	bool GetAppliedTransactionDelta(const FString& TransferId, TArray<FItemData>& OutDelta) const
	{
		if (const FAppliedInventoryDelta* Delta = AppliedTransactionDeltas.Find(TransferId))
		{
			OutDelta = Delta->Changes;
			return true;
		}
		return false;
	}

	/** 本事务之后是否还有别的事务应用过背包修改；用于拒绝把整份旧快照写回。 */
	bool HasNewerAppliedTransaction(const FString& TransferId) const
	{
		if (TransferId.IsEmpty())
		{
			return false;
		}
		if (const int64* Sequence = AppliedTransactionSequences.Find(TransferId))
		{
			return LastAppliedTransactionSequence > *Sequence;
		}
		// 兼容旧存档：没有序号时无法区分同秒事务，只要还存在其他回执就保守判定为可能有更新事务。
		const int64* Timestamp = AppliedTransactionUnixSeconds.Find(TransferId);
		if (!Timestamp)
		{
			return false;
		}
		for (const TPair<FString, int64>& Pair : AppliedTransactionUnixSeconds)
		{
			if (Pair.Key != TransferId && Pair.Value >= *Timestamp)
			{
				return true;
			}
		}
		return false;
	}

	int32 PruneFinalizedTransactions(const TSet<FString>& ActiveTransactionIds)
	{
		int32 RemovedCount = 0;
		for (auto It = AppliedStorageTransfers.CreateIterator(); It; ++It)
		{
			if (!ActiveTransactionIds.Contains(*It))
			{
				AppliedTransactionUnixSeconds.Remove(*It);
				AppliedTransactionSequences.Remove(*It);
				AppliedTransactionDeltas.Remove(*It);
				AppliedTransactionSignatures.Remove(*It);
				It.RemoveCurrent();
				++RemovedCount;
			}
		}
		return RemovedCount;
	}

	const TMap<FString, FRecoveryItemTransactionJournal>& GetPendingRecoveryItemTransactions() const
	{
		return PendingRecoveryItemTransactions;
	}

	void AddPendingRecoveryItemTransaction(const FRecoveryItemTransactionJournal& Journal)
	{
		if (!Journal.TransactionId.IsEmpty())
		{
			PendingRecoveryItemTransactions.Add(Journal.TransactionId, Journal);
		}
	}

	void RemovePendingRecoveryItemTransaction(const FString& TransactionId)
	{
		PendingRecoveryItemTransactions.Remove(TransactionId);
	}
};
