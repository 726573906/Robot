#pragma once

#include "CoreMinimal.h"
#include "BaseSaveGame.h"
#include "Robot/Core/Prompt/RobotPromptSubsystem.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SaveGameSubsystem.generated.h"

class ULocalPlayer;
struct FRobotPlayerLifecycleContext;

DECLARE_LOG_CATEGORY_EXTERN(LogRobotSaveGame, Log, All);

enum class ERobotSaveScope : uint8
{
	Player,
	World,
	Local
};

struct ROBOT_API FRobotSaveId
{
	ERobotSaveScope Scope = ERobotSaveScope::Local;
	FString OwnerKey;
	FString SlotName;

	bool IsValid() const;
	FString ToCacheKey() const;
	FString ToDebugString() const;
};

using FRobotLoadSaveCallback = TFunction<void(bool bWasSuccessful, UBaseSaveGame* InSaveGame)>;
using FRobotLoadSaveDetailedCallback = TFunction<void(bool bWasSuccessful, bool bSaveNotFound, UBaseSaveGame* InSaveGame)>;
using FRobotWriteSaveCallback = TFunction<void(bool bWasSuccessful)>;

/**
 * 单个逻辑存档的唯一生命周期状态。
 *
 * 规则：禁止用 bLoaded/bDirty/bSaving/bFailed 等 bool 拼接数据状态。状态只能从这里判断；
 * 观察平台 API 某次返回结果的 bSaw* 字段不是生命周期状态，仅用于本次加载错误分类。
 */
UENUM(BlueprintType)
enum class ERobotSaveRuntimeState : uint8
{
	Unloaded,
	Loading,
	Loaded,
	Changed,
	Saving,
	ChangedWhileSaving,
	SaveSucceeded,
	SaveFailed,
	LoadFailed,
	AwaitingRecoveryDecision,
	RecoveryPending,
	RecoverySaving,
	ReadOnly
};

/** 每个逻辑存档键独立运行，任何一个键失败都不能阻断其他玩家。 */
struct FRobotSaveSlotState
{
	ERobotSaveRuntimeState RuntimeState = ERobotSaveRuntimeState::Unloaded;
	/** 每次业务变化递增；防止旧快照成功回调清除保存期间产生的新变化。 */
	uint64 SaveDataChangeSerial = 0;
	uint64 ActiveSnapshotChangeSerial = 0;
	/** 非零表示保存进行期间又收到过显式保存请求；这里只是请求标记，不提前创建快照。 */
	uint64 QueuedSnapshotChangeSerial = 0;
	/** 以下 bSaw* 只记录一次平台读取的观测结果，不表示存档生命周期。 */
	bool bSawExistingSlot = false;
	bool bSaveExistenceCheckFailed = false;
	uint64 Generation = 0;
	uint64 RequestId = 0;
	FUniqueNetIdRepl UserId;
	FString SlotName;
	TArray<FRobotLoadSaveDetailedCallback> LoadCallbacks;
	TArray<FRobotWriteSaveCallback> ActiveSaveCallbacks;
	TArray<FRobotWriteSaveCallback> QueuedSaveCallbacks;

	void ResetChangeTracking()
	{
		SaveDataChangeSerial = 0;
		ActiveSnapshotChangeSerial = 0;
		QueuedSnapshotChangeSerial = 0;
	}

	void RecordBusinessChange()
	{
		++SaveDataChangeSerial;
		RuntimeState = IsSaveActive()
			? ERobotSaveRuntimeState::ChangedWhileSaving : ERobotSaveRuntimeState::Changed;
	}

	void BeginSavingSnapshot(const bool bRecoverySave = false)
	{
		if (bRecoverySave)
		{
			RuntimeState = ERobotSaveRuntimeState::RecoverySaving;
			return;
		}
		RuntimeState = SaveDataChangeSerial == ActiveSnapshotChangeSerial
			? ERobotSaveRuntimeState::Saving : ERobotSaveRuntimeState::ChangedWhileSaving;
	}

	bool CompleteSuccessfulSnapshot(const bool bBusinessEquivalent)
	{
		const bool bHasUncommittedChanges = !bBusinessEquivalent
			|| SaveDataChangeSerial != ActiveSnapshotChangeSerial;
		RuntimeState = bHasUncommittedChanges
			? ERobotSaveRuntimeState::Changed : ERobotSaveRuntimeState::SaveSucceeded;
		return bHasUncommittedChanges;
	}

	void MarkSnapshotFailed()
	{
		RuntimeState = ERobotSaveRuntimeState::SaveFailed;
	}

	bool NeedsNewSnapshot() const
	{
		return RuntimeState == ERobotSaveRuntimeState::Changed
			|| RuntimeState == ERobotSaveRuntimeState::ChangedWhileSaving
			|| RuntimeState == ERobotSaveRuntimeState::SaveFailed;
	}

	bool HasUncommittedData() const
	{
		return RuntimeState == ERobotSaveRuntimeState::Changed
			|| RuntimeState == ERobotSaveRuntimeState::Saving
			|| RuntimeState == ERobotSaveRuntimeState::ChangedWhileSaving
			|| RuntimeState == ERobotSaveRuntimeState::SaveFailed
			|| RuntimeState == ERobotSaveRuntimeState::RecoverySaving;
	}

	bool IsLoadActive() const { return RuntimeState == ERobotSaveRuntimeState::Loading; }
	bool IsSaveActive() const
	{
		return RuntimeState == ERobotSaveRuntimeState::Saving
			|| RuntimeState == ERobotSaveRuntimeState::ChangedWhileSaving
			|| RuntimeState == ERobotSaveRuntimeState::RecoverySaving;
	}
	bool IsOperationActive() const { return IsLoadActive() || IsSaveActive(); }
	bool IsReadOnly() const
	{
		return RuntimeState == ERobotSaveRuntimeState::ReadOnly
			|| RuntimeState == ERobotSaveRuntimeState::LoadFailed
			|| RuntimeState == ERobotSaveRuntimeState::AwaitingRecoveryDecision;
	}
	bool IsAwaitingRecoveryDecision() const
	{
		return RuntimeState == ERobotSaveRuntimeState::AwaitingRecoveryDecision;
	}
	bool IsRecoveryLoadBlocked() const
	{
		return RuntimeState == ERobotSaveRuntimeState::AwaitingRecoveryDecision
			|| RuntimeState == ERobotSaveRuntimeState::RecoveryPending
			|| RuntimeState == ERobotSaveRuntimeState::RecoverySaving;
	}
};

UCLASS()
/**
 * 本地存档统一门面。
 *
 * 存档模块规范（最高优先级，任何新代码都必须遵守）：
 *
	 * 1. 不卡死：游戏线程禁止等待平台存档 I/O；所有运行时读写必须使用
	 *    AsyncLoadGameFromSlot/AsyncSaveGameToSlot。每个请求都有代次、请求号和
	 *    超时终止路径，迟到回调直接丢弃。
 *
 * 2. 不卡顿：每个逻辑 SaveKey 只能有一个在途保存；普通保存只保留最新快照，
 *    不能无限增长队列。玩家 A 的存档失败不得锁住玩家 B 或世界存档。
 *
 * 3. 不静默失败：任何损坏、版本不支持、迁移失败、正式槽写入失败、
 *    完整性构建失败和超时，都必须同时 UE_LOG 并通过游戏事件/玩家提示
 *    ReportStorageIssue 告知。没有控制器时仍必须写日志。
 *
 * 4. 简单可靠：每个逻辑存档只有一个正式槽。登录时读取一次并校验，成功后以内存
 *    对象为唯一工作副本；运行期间禁止动态重新加载。保存时只把不可变内存快照异步
 *    写入正式槽，并以保存前完整校验和 UE 平台写入回调确认结果。失败不覆盖内存数据，
 *    下一次脏保存继续尝试。
 *
 * 5. 加载安全边界：只有正式槽明确不存在时才创建首次默认档。只要发现已有
 *    存档但损坏、版本不兼容、身份不匹配、读取超时或读取失败，必须保留原槽、记录
 *    日志并发送玩家事件，加载回调返回失败，阻止玩家进入；绝不能把读取失败当成
 *    “不存在”而自动创建空档覆盖旧数据。
 *
 * 6. 版本：先按旧版本规则校验，再逐级迁移；未来版本只读保护，绝不允许旧客户端
 *    覆盖新客户端数据。完整性 Hash 只防偶发损坏，不是防作弊签名。
 *
 * 7. 多玩家：槽名由 Scope/OwnerKey/SlotName 的稳定 Hash 生成，UserIndex 只作为
 *    平台 API 参数，不能作为玩家身份。所有业务只能通过本类进入平台存档系统。
 *
 * 8. 跨存档事务：USaveGame 槽之间没有真正 ACID 原子提交；货币、背包、奖励和
 *    玩家间交易必须带 TransactionId 写入业务事务日志，重启后按幂等规则恢复。
 *
 * 9. 只保存变化：子模块业务数据改变后必须调用 MarkSaveDataChanged；统一自动保存
 *    只处理已加载且发生变化的槽位。变更序号属于内存并发控制，旧异步快照成功时
 *    不得清除保存期间产生的新变化；写失败进入 SaveFailed，等待下一次存档事件。已经调用
 *    Server_SaveSaveGame/ServerSaveGame 的事务路径会自动登记变化，不需要重复标记；
 *    只有“先改运行态、等统一事件再生成 SaveGame 快照”的模块必须显式标记，并在
 *    PrepareDataForUnifiedSave 中生成一致工作对象；事务未完成时用
 *    CanParticipateInUnifiedAutoSave 阻止统一调度截取中间态。
 *
 * 一句话：失败必须可见，异步必须有界，旧档不能被未知状态覆盖，游戏不能因存档卡住。
 */
class ROBOT_API USaveGameSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

#if WITH_DEV_AUTOMATION_TESTS
	friend class FRobotSaveCommitBaselineTest;
#endif

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static bool ValidateAllLoadedPlayerIdentities(UGameInstance* GameInstance,
		const FUniqueNetIdRepl& UserId, const FString& ExpectedPlayerAccountId);
	static void InvalidateCachedPlayerSaves(UGameInstance* GameInstance,
		const FUniqueNetIdRepl& UserId);
	/** 玩家明确确认后，所有等待恢复决定的存档都创建新档并完成一次验证保存。 */
	static bool ConfirmCreateNewSaveForPlayer(UGameInstance* GameInstance,
		const FUniqueNetIdRepl& UserId);
	/** 玩家取消恢复，所有等待中的存档以失败结束，原存档保持不变。 */
	static bool CancelSaveRecoveryForPlayer(UGameInstance* GameInstance,
		const FUniqueNetIdRepl& UserId);
	/**
	 * 只读查询玩家所有存档模块的聚合状态，不加载磁盘、不修改状态。
	 * 多模块同时存在时返回优先级最高的状态，确保 UI 不会把一个模块的 Loaded
	 * 误认为整个玩家存档已经可以进入。
	 */
	static ERobotSaveRuntimeState GetPlayerSaveRuntimeState(UGameInstance* GameInstance,
		const FUniqueNetIdRepl& UserId);
	/** 由服务器统一自动保存调度器调用；一次保存当前作用域下所有已加载模块。 */
	static void AutoSaveAllForUser(UGameInstance* GameInstance,
		const FUniqueNetIdRepl& UserId);

	void Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveCallback Callback);
	void Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveDetailedCallback Callback);
	/** 保留原生损坏槽不删除；UE 平台接口不提供跨平台重命名，因此这里只记录恢复现场。 */
	bool PreserveCorruptSaveForRecovery(const FUniqueNetIdRepl& UserId,
		const FString& SlotName = FString());
	void Server_SaveSaveGame(const FUniqueNetIdRepl& UserId, UBaseSaveGame* InSaveGame,
		const FRobotWriteSaveCallback& OnSaveComplete);
	void ServerSaveGame(const FUniqueNetIdRepl& UserId);
	void ServerSaveGame(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& OnSaveComplete);
	/** 查询本存档模块的内存状态；不触发加载，也不改变任何状态。 */
	ERobotSaveRuntimeState GetSaveRuntimeState(const FUniqueNetIdRepl& UserId) const;

	FUniqueNetIdRepl Client_GetPlatformUserId(const ULocalPlayer* LocalPlayer = nullptr) const;
	FRobotSaveId ResolveSaveId(const FUniqueNetIdRepl& UserId, const FString& SlotName = FString()) const;

protected:
	template <typename T>
	T* GetSaveGame(const FUniqueNetIdRepl& UserId);
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const;
	virtual FString GetSlotName() const;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass();
	/** 子模块可阻止统一调度在事务中间建立快照；显式事务保存不受此接口影响。 */
	virtual bool CanParticipateInUnifiedAutoSave(const FUniqueNetIdRepl& UserId) const { return true; }
	/** 统一保存建立快照前，让运行态模块把最新数据复制进 SaveGame 工作对象。 */
	virtual bool PrepareDataForUnifiedSave(const FUniqueNetIdRepl& UserId) { return true; }
	/** 子模块内存存档发生业务变化时调用；只标记，不在调用点启动磁盘 I/O。 */
	void MarkSaveDataChanged(const FUniqueNetIdRepl& UserId);
	/** 查询指定逻辑存档是否仍有未完成提交的数据（包含正在保存或保存中再次变化）。 */
	bool HasUncommittedSaveData(const FUniqueNetIdRepl& UserId) const;
	/** 统一自动保存完成后通知子模块收敛自己的运行态脏标记。 */
	virtual void OnUnifiedAutoSaveCompleted(const FUniqueNetIdRepl& UserId, bool bSucceeded) {}
	void InitSaveGame(const FUniqueNetIdRepl& UserId);
	bool EnsureSaveGameAfterLoad(const FUniqueNetIdRepl& UserId, bool bSucceeded, bool bSaveNotFound);
	virtual void Init(const FUniqueNetIdRepl& UserId);

private:
	void FinishLoad(const FUniqueNetIdRepl& UserId, const FString& Key, bool bWasSuccessful,
		bool bSaveNotFound, UBaseSaveGame* SaveGame);
	UBaseSaveGame* CreateFreshSave(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const FString& Key, bool bPreserveExisting, bool bNotifyPlayer, const TCHAR* Reason,
		bool bScheduleInitialSave = true);
	void ScheduleDeferredSave(const FUniqueNetIdRepl& UserId, const FString& Key, float DelaySeconds);
	void NotifySaveRecovery(const FUniqueNetIdRepl& UserId, FName Code, const FText& Message,
		ERobotPromptSeverity Severity = ERobotPromptSeverity::Warning);
	void ReportStorageIssue(const FUniqueNetIdRepl& UserId, const FString& Key, FName Code,
		const FText& Message, ERobotPromptSeverity Severity = ERobotPromptSeverity::Error);

	FRobotLoadSaveDetailedCallback GuardLoadCallback(const FUniqueNetIdRepl& UserId,
		FRobotLoadSaveDetailedCallback Callback) const;
	FRobotWriteSaveCallback GuardWriteCallback(const FUniqueNetIdRepl& UserId,
		FRobotWriteSaveCallback Callback) const;

	bool IsExpectedSaveClass(const UBaseSaveGame* SaveGame) const;
	/** 为不可变快照推进版本、刷新完整对象 Hash，并验证 UE 序列化结果和大小。 */
	bool FinalizeSaveSnapshot(UBaseSaveGame* SaveGame) const;
	/** 将已确认落盘的元数据同步回工作对象，保证下一次保存从正确 Revision 继续。 */
	bool ApplyPersistedMetadata(UBaseSaveGame* Working, const UBaseSaveGame* PersistedSnapshot,
		bool bBusinessChanged) const;
	bool MigrateAndValidateSave(UBaseSaveGame* SaveGame) const;
	bool ValidateLoadedObject(UBaseSaveGame* SaveGame, bool& bOutMigrated, bool& bOutFutureVersion);
	bool IsCurrentOperation(const FString& Key, uint64 Generation, uint64 RequestId) const;

	UBaseSaveGame* PrepareSaveSnapshot(UBaseSaveGame* Source);
	void StartSave(const FString& Key);
	void FinishSave(const FString& Key, uint64 Generation, uint64 RequestId, bool bSucceeded);
	void StartLoadMain(const FString& Key, uint64 Generation, uint64 RequestId);
	void HandleLoadMain(const FString& Key, uint64 Generation, uint64 RequestId, USaveGame* LoadedSave);
	void HandleMainSaved(const FString& Key, uint64 Generation, uint64 RequestId, bool bSucceeded);
	void HandleOperationTimeout(const FString& Key, uint64 Generation, uint64 RequestId);
	void ArmOperationTimeout(const FString& Key, uint64 Generation, uint64 RequestId);
	void BeginRecoveryDecision(const FString& Key, FName Code, const FText& Message);
	void HandleRecoveryDecisionTimeout(const FString& Key);
	bool ConfirmCreateNewSaveInternal(const FUniqueNetIdRepl& UserId);
	bool CancelSaveRecoveryInternal(const FUniqueNetIdRepl& UserId);

	/** 单一正式槽名；不接受 Tmp/Backup 等第二写入目标。 */
	FString GetPhysicalSlotName(const FString& Key) const;
	void InvalidateSaveGenerationAndPendingWrites(const FString& Key);
	void CancelSaveTimer(const FString& Key);
	void CancelOperationTimer(const FString& Key);
	bool ValidateLoadedPlayerIdentity(const FUniqueNetIdRepl& UserId,
		const FString& ExpectedPlayerAccountId);

	TMap<FString, FRobotSaveSlotState> SlotStates;
	TMap<FString, FTimerHandle> DeferredSaveTimers;
	TMap<FString, FTimerHandle> OperationTimeoutTimers;
	TMap<FString, FTimerHandle> RecoveryDecisionTimers;
	TMap<FString, FUniqueNetIdRepl> DeferredSaveUsers;

	UPROPERTY()
	TMap<FString, TObjectPtr<UBaseSaveGame>> AllSaveGames;
	UPROPERTY()
	TMap<FString, TObjectPtr<UBaseSaveGame>> ActiveSaveSnapshots;
	TSet<FString> DirtySaveKeys;
	bool bIsDeinitializing = false;
};

template <typename T>
T* USaveGameSubsystem::GetSaveGame(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	return SaveId.IsValid() ? Cast<T>(AllSaveGames.FindRef(SaveId.ToCacheKey())) : nullptr;
}
