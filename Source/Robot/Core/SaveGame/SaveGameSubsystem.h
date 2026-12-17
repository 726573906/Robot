
#pragma once

#include "CoreMinimal.h"
#include "BaseSaveGame.h"
#include "SaveGamePersistenceRules.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SaveGameSubsystem.generated.h"

class IOnlineSubsystem;
class IOnlineUserCloud;
class ULocalPlayer;
struct FRobotPlayerLifecycleContext;

enum class ERobotSaveScope : uint8
{
	Player,
	World,
	Local
};

UENUM(BlueprintType)
enum class ERobotSaveConflictResolution : uint8
{
	KeepLocal,
	KeepCloud,
	ContinueOffline,
	/** 显式选择有效分支中 revision 较高的一支；仍会保留败方归档。 */
	KeepNewest,
	/** 需要上层提供具体分支 ID；未提供时保持 ConflictPending。 */
	KeepSpecific,
	/** 当前业务没有通用 Merge 语义，未实现时保持 ConflictPending。 */
	Merge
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
/** 写回调：true 表示数据已落本地存档；云端是否同步完成请用 HasPendingCloudUpload 查询。 */
using FRobotWriteSaveCallback = TFunction<void(bool bWasSuccessful)>;
using FRobotLocalWriteCallback = TFunction<void(bool bWasSuccessful, bool bRevisionConflict)>;

struct FRobotPendingCloudWrite
{
	FUniqueNetIdRepl UserId;
	FString SlotName;
	TArray<uint8> ActiveData;
	TArray<uint8> QueuedData;
	TArray<FRobotWriteSaveCallback> ActiveCallbacks;
	TArray<FRobotWriteSaveCallback> QueuedCallbacks;
	bool bActiveLocalBackupSucceeded = false;
	bool bQueuedLocalBackupSucceeded = false;
	bool bHasQueuedWrite = false;
	int32 CloudRetryCount = 0;
	int32 MaxCloudRetries = 3;
	int64 ActiveRevision = 0;
	int64 QueuedRevision = 0;
};

struct FRobotSaveCandidate
{
	UBaseSaveGame* SaveGame = nullptr;
	TArray<uint8> SerializedData;
	int64 Revision = 0;
	int64 SavedAtUnixSeconds = 0;
	ESaveIntegrity Integrity = ESaveIntegrity::Missing;
	bool bValid = false;
	/** 两个完整候选同 revision 但内容不同；候选本身仍分别是 Valid。 */
	bool bHasConflictSibling = false;

	bool IsValid() const { return Integrity == ESaveIntegrity::Valid && bValid && SaveGame != nullptr; }
};

struct FRobotLocalWriteRequest
{
	FUniqueNetIdRepl UserId;
	FString SlotName;
	TArray<uint8> Data;
	int64 ExpectedBaseRevision = 0;
	int32 RetryCount = 0;
	FRobotLocalWriteCallback Completion;
};

struct FRobotPendingLocalWrites
{
	TArray<FRobotLocalWriteRequest> Requests;
	bool bWriteActive = false;
};

struct FRobotOfflineCloudWrite
{
	FUniqueNetIdRepl UserId;
	FString SlotName;
	TArray<uint8> Data;
	ESaveCloudSyncState State = ESaveCloudSyncState::Reconciling;
	ECloudReadOutcome LastReadOutcome = ECloudReadOutcome::Success;
	uint64 RequestId = 0;
	int32 RetryCount = 0;
	int64 NextRetryUnixSeconds = 0;
};

struct FRobotCloudEnumerationRequest
{
	FUniqueNetIdRepl UserId;
	FString SlotName;
	FString Key;
	uint64 RequestId = 0;
};

UCLASS()
/**
 * 统一存档门面，以 C:/Users/x/Desktop/存档.txt 为规范，固定流程为：
 * gameplay -> 内存工作副本（dirty）-> 本地原子落盘（权威）-> 云端异步搬运（非阻断）。
 *
 * 启动：同时检查 main/bak/tmp，校验 envelope、schema/content version、checksum 和业务数据，
 * 只在有效候选中按 revision 选最新；无法读取时隔离原文件并创建新档，不让玩家卡在登录流程。
 * 保存：业务只修改内存并标记 dirty；序列化完整快照后在后台执行 tmp -> flush/close ->
 * main 置换，原 main 保留为 bak。只有本地原子写成功才清 dirty，较新磁盘 revision 会拒绝旧内存覆盖。
 * 云端：本地写成功即为业务保存成功；云不可用只保留跨重启上传日志并重试，不得阻断游戏。
 * CloudBaseRevision 是上次成功同步基线；两端都偏离同一基线时必须保留两支并等待选择，
 * 不能静默选边。UpdatedAt 和 DeviceId 只用于展示/排障，不参与冲突胜负。
 * 故障验收必须覆盖：半写、损坏、无权限、磁盘满、云超时/断网、进程中断、双端离线修改与迟到回调。
 * 所有文件写入只能从本类进入，业务模块不得直接读写存档文件或平台云接口。
 *
 * 《存档.txt》规范流程备注（实现和审查时不得违反）：
 *
 * 1. 三层职责
 *    - 内存：进程内唯一工作副本，业务高频修改只改内存并标记 dirty；崩溃会丢，所以关键节点尽快落本地。
 *    - 本地：offline-first 持久真源，断网也能完整游玩；本地写成功就是存档成功。
 *    - 云端：只是跨设备搬运和异地容灾，不是本地上级；云失败进持久队列，绝不阻断本地保存。
 *
 * 2. 单向数据流与单一入口
 *    gameplay 事件 -> 内存 dirty -> 本地完整快照 -> 后台云上传。
 *    内存改动可高频，本地写入要防抖/分级，云上传要合并并只在安全时机触发。
 *    任何业务、平台或组件都不得绕过本门面覆盖同一文件。
 *
 * 3. 本地原子落盘与回退
 *    写 save.tmp -> Flush/Close -> 原 main 转 bak -> tmp 替换 main。任意时刻至少保有旧完整档或新完整档。
 *    启动同时验证 main/bak/tmp，检查魔数、封装版本、长度、checksum、schema/content 和业务不变量；
 *    只在有效候选中按 revision 选择。损坏分支必须隔离保留，不能用空档直接覆盖。
 *    目录必须使用 UE Saved/平台用户目录，禁止安装目录。
 *
 * 4. 版本元数据与三方比较
 *    每份快照必须携带 schemaVersion、contentVersion、updatedAt、deviceId、revision、checksum 和 base。
 *    base = 上次明确成功同步的云 revision；localChanged = localRevision != base；cloudChanged = cloudRevision != base。
 *    只有本地变化才上传，只有云端变化才下载，两端都变则是真冲突，都未变则不操作。
 *    updatedAt 可被改时区/系统时间污染，只用于人类展示，不得用它决定哪个分支获胜。
 *    待上传日志也是一个本地分支，重启后必须先读云并比较，禁止看到日志就盲上传。
 *
 * 5. 云传输和冲突
 *    上传前已有本地完整快照和跨重启待上传标记；下载必须先落临时候选、验证后再替换 main。
 *    云写失败/超时只记录并重试，业务回调在本地落盘后立即成功。上传队列 revision 只能前进，禁止降级覆盖。
 *    真冲突必须展示本机/云端的人类可读摘要，提供保留本机、保留云端、先离线玩三种选择。
 *    无论选哪个，败方分支先在本地留备份；不可自动判定时宁可询问，不可静默丢进度。
 *
 * 6. 安全边界
 *    客户端加密/HMAC 只能提高篡改成本；付费货币、排行榜和影响他人的数据必须服务端权威校验。
 *    新版结构必须明确 schema 迁移/最低客户端版本；本项目当前选择不兼容旧存档，版本不同就隔离重建。
 *
 * 7. 上线前必测
 *    A/B 双端离线推进后依次联网、双端同时在线写、上传中断网、弱网高频同步、系统时间错误、
 *    新版存档给旧客户端、磁盘满/无权限、进程在 tmp/main 替换各阶段中断、账号注销/换设备首次拉取，
 *    以及选择本机/云端后败方备份仍可恢复。
 *
 * 一句话：内存随时可改、本地立即落稳、云晚点追赶；冲突靠 revision 发现、靠玩家拍板、靠备份兜底。
 */
class ROBOT_API USaveGameSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	/** 在角色永久身份绑定完成后，统一校验当前 GameInstance 中已经加载的全部玩家存档。 */
	static bool ValidateAllLoadedPlayerIdentities(UGameInstance* GameInstance,
		const FUniqueNetIdRepl& UserId, const FString& ExpectedPlayerAccountId);
	/** 生命周期超时释放后丢弃旧内存缓存，避免下一次登录复用上一生命周期对象。 */
	static void InvalidateCachedPlayerSaves(UGameInstance* GameInstance, const FUniqueNetIdRepl& UserId);
	/** 是否仍有该玩家的本地、云端或防抖写入未完成。 */
	static bool HasAnyPendingWritesForUser(UGameInstance* GameInstance, const FUniqueNetIdRepl& UserId);

	void Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveCallback Callback);
	void Server_LoadSaveGame(const FUniqueNetIdRepl& UserId, FRobotLoadSaveDetailedCallback Callback);
	/** 隔离损坏存档文件，避免下次启动时把空存档覆盖到原路径。 */
	bool QuarantineCorruptSave(const FUniqueNetIdRepl& UserId, const FString& SlotName = FString());
	void Server_SaveSaveGame(const FUniqueNetIdRepl& UserId, UBaseSaveGame* InSaveGame, const FRobotWriteSaveCallback& OnSaveComplete);
	void ServerSaveGame(const FUniqueNetIdRepl& UserId);
	void ServerSaveGame(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& OnSaveComplete);
	/**
	 * 解除某个云写入超时槽位的隔离并立即重试离线上传。
	 * 超时请求没有回调时无法由平台自动判断其最终状态，因此该操作应由
	 * 运维/上层确认旧请求已停止后调用，避免旧回调覆盖新写入。
	 */
	bool Server_ReleaseTimedOutCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName);
	/** 该槽位是否仍有未上传/超时隔离的云端写入（本地回调成功并不代表已上云）。 */
	bool HasPendingCloudUpload(const FUniqueNetIdRepl& UserId, const FString& SlotName = FString()) const;
	/** 显式释放云协调超时状态；仅在上层确认旧平台请求已结束时使用。 */
	bool Server_ReleaseTimedOutCloudReconciliation(const FUniqueNetIdRepl& UserId, const FString& SlotName);
	/** 解决本地/云端双向修改冲突；未选择前默认继续使用本机并暂停该槽位云同步。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="SaveGame|Conflict")
	bool Server_ResolveCloudConflict(const FUniqueNetIdRepl& UserId,
		ERobotSaveConflictResolution Resolution);
	/** KeepSpecific 的 C++ 入口；BranchId 固定为 Primary 或 Secondary。 */
	bool Server_ResolveSpecificConflictBranch(const FUniqueNetIdRepl& UserId, const FString& BranchId);
	FUniqueNetIdRepl Client_GetPlatformUserId(const ULocalPlayer* LocalPlayer = nullptr) const;
	FRobotSaveId ResolveSaveId(const FUniqueNetIdRepl& UserId, const FString& SlotName = FString()) const;
	FString GetResolvedSavePath(const FUniqueNetIdRepl& UserId, const FString& SlotName = FString()) const;

protected:
	template <typename T>
	T* GetSaveGame(const FUniqueNetIdRepl& UserId);
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const;
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const;
	virtual FString GetSlotName() const;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass();
	/** 业务存档可重写该纯合并入口；默认不具备通用 Merge 语义，冲突保持待处理。 */
	virtual bool MergeConflictCandidates(const FRobotSaveCandidate& Primary,
		const FRobotSaveCandidate& Secondary, TArray<uint8>& OutMergedData) const;
	void InitSaveGame(const FUniqueNetIdRepl& UserId);
	/** 加载失败时区分首次运行与损坏文件；返回是否可继续使用存档。 */
	bool EnsureSaveGameAfterLoad(const FUniqueNetIdRepl& UserId, bool bSucceeded, bool bSaveNotFound);
	virtual void Init(const FUniqueNetIdRepl& UserId);

private:
	void OnLoadGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName);
	void OnEnumerateCloudFilesComplete(bool bWasSuccessful, const FUniqueNetId& UserId);
	void OnSaveGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName);
	void LoadLocalSave(const FUniqueNetIdRepl& UserId, const FString& SlotName, const FString& Key,
		const FRobotSaveCandidate* CloudCandidate = nullptr, bool bCloudFileFound = false);
	void MaterializeCloudCandidate(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const FString& Key, const TArray<uint8>& CloudData, bool bCloudFileFound);
	void FinishCloudMaterialization(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const FString& Key, TArray<uint8>&& CloudData, bool bCloudFileFound, bool bWriteSucceeded);
	void MaterializePendingUploadCandidate(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const FString& Key, const TArray<uint8>& Data, bool bCloudReadSucceeded, bool bUploadAfter);
	void FinishPendingUploadMaterialization(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const FString& Key, TArray<uint8>&& Data, bool bCloudReadSucceeded,
		bool bUploadAfter, bool bWriteSucceeded);
	void FinishLoad(const FString& Key, bool bWasSuccessful, bool bSaveNotFound, UBaseSaveGame* SaveGame);
	UBaseSaveGame* CreateFreshSave(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const FString& Key, bool bArchiveExisting, bool bNotifyPlayer, const TCHAR* Reason);
	void RecreateStorageAfterWriteFailure(const FString& Key, const FUniqueNetIdRepl& UserId,
		const FString& SlotName, const TCHAR* Reason);
	void RecoverFromRevisionConflict(const FString& Key, const FUniqueNetIdRepl& UserId,
		const FString& SlotName);
	void ScheduleDeferredSave(const FUniqueNetIdRepl& UserId, const FString& Key, float DelaySeconds);
	void NotifySaveRecovery(const FUniqueNetIdRepl& UserId, FName Code, const FText& Message);
	FRobotLoadSaveDetailedCallback GuardLoadCallback(const FUniqueNetIdRepl& UserId,
		FRobotLoadSaveDetailedCallback Callback) const;
	FRobotWriteSaveCallback GuardWriteCallback(const FUniqueNetIdRepl& UserId,
		FRobotWriteSaveCallback Callback) const;
	bool IsExpectedSaveClass(const UBaseSaveGame* SaveGame) const;
	bool BuildSaveData(UBaseSaveGame* SaveGame, TArray<uint8>& OutData,
		bool bAdvanceRevision = true) const;
	FRobotSaveCandidate ParseSaveData(const TArray<uint8>& Data) const;
	/** 统一完整性入口：ParseSaveData 之外禁止自行读取 header 判断有效性。 */
	FRobotSaveCandidate AssessSaveData(const TArray<uint8>& Data) const;
	bool MigrateAndValidateSave(UBaseSaveGame* SaveGame) const;
	FRobotSaveCandidate LoadLocalCandidate(const FUniqueNetIdRepl& UserId, const FString& SlotName);
	bool PreflightLocalWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const TArray<uint8>& Data);
	static bool IsCandidateNewer(const FRobotSaveCandidate& Candidate, const FRobotSaveCandidate& Other);
	bool SaveLocalData(const FUniqueNetIdRepl& UserId, const FString& SlotName, const TArray<uint8>& Data) const;
	void QueueLocalWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, TArray<uint8>&& Data,
		int64 ExpectedBaseRevision, FRobotLocalWriteCallback Completion);
	void StartLocalWrite(const FString& Key);
	void FinishLocalWrite(const FString& Key, bool bSucceeded, bool bRevisionConflict);
	static bool WriteLocalDataToPath(const FString& Path, const FString& BackupPath, const TArray<uint8>& Data,
		int64 ExpectedBaseRevision, bool bCheckRevision, bool& bOutRevisionConflict,
		float LockTimeoutSeconds = 5.0f);
	static bool WriteAtomicBytesToPath(const FString& Path, const FString& BackupPath,
		const TArray<uint8>& Data, float LockTimeoutSeconds = 5.0f);
	void QueueDebouncedSave(const FUniqueNetIdRepl& UserId);
	void QueueCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, TArray<uint8>&& Data, bool bLocalBackupSucceeded, const FRobotWriteSaveCallback& Callback);
	void StartCloudWrite(const FString& Key);
	void FinishCloudWrite(const FString& Key, bool bCloudSucceeded);
	void HandleCloudWriteTimeout(const FString& Key);
	void CommitCloudBaseRevision(const FString& Key, int64 CloudRevision);
	bool ValidateLoadedPlayerIdentity(const FUniqueNetIdRepl& UserId,
		const FString& ExpectedPlayerAccountId);
	bool HasPendingWritesForUser(const FUniqueNetIdRepl& UserId) const;
	void CacheOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, const TArray<uint8>& Data);
	void FlushOfflineCloudWrites();
	void StartCloudReconciliation(const FString& Key, const FRobotOfflineCloudWrite& Pending);
	void HandleCloudReconciliation(const FString& Key, const FUniqueNetIdRepl& UserId,
		const FString& SlotName, ECloudReadOutcome ReadOutcome, const FRobotSaveCandidate& CloudCandidate,
		uint64 RequestId);
	void HandleCloudReconciliationTimeout(const FString& Key, uint64 RequestId);
	bool PersistCloudSyncState(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const FRobotCloudSyncSnapshot& Snapshot) const;
	bool LoadCloudSyncState(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		FRobotCloudSyncSnapshot& OutSnapshot) const;
	bool RemoveCloudSyncState(const FUniqueNetIdRepl& UserId, const FString& SlotName) const;
	FString GetCloudSyncStatePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	bool QuarantineFile(const FString& Path, const FString& Category, const FString& ConflictId = FString()) const;
	bool ArchiveConflictBranch(const FString& Path, const TArray<uint8>& Data, const FString& ConflictId) const;
	bool IsCloudFileListed(const FUniqueNetId& UserId, const FString& FileName) const;
	ECloudReadOutcome ClassifyCloudRead(const FUniqueNetId& UserId, const FString& FileName,
		bool bCallbackSucceeded, bool bContentsAvailable) const;
	bool LoadPersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		TArray<uint8>& OutData);
	bool PersistOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const TArray<uint8>& Data) const;
	bool RemovePersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName) const;

	IOnlineSubsystem* GetCloudSubsystem() const;
	TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> GetCloudInterface() const;
	bool CanUseCloudForUser(const FUniqueNetIdRepl& UserId) const;
	bool ShouldUseCloudForUser(const FUniqueNetIdRepl& UserId) const;
	void EnsureCloudDelegates();
	void ClearCloudDelegates();

	FString GetSavePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	FString GetBackupSavePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	FString GetOfflineCloudWritePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	FString GetUserIdSlotName(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	static FString GetSaveOwnerFolder(const FRobotSaveId& SaveId);

	FDelegateHandle OnLoadGameCompleteDelegateHandle;
	FDelegateHandle OnSaveGameCompleteDelegateHandle;
	FDelegateHandle OnEnumerateCloudFilesCompleteDelegateHandle;
	TSet<FString> ActiveLoadKeys;
	TMap<FString, TArray<FRobotLoadSaveCallback>> LoadHandlers;
	TMap<FString, TArray<FRobotLoadSaveDetailedCallback>> DetailedLoadHandlers;
	/** 云读取超时后隔离该槽位，直到旧请求迟到回调被消费，防止回调串单。 */
	TSet<FString> TimedOutCloudReadKeys;
	TMap<FString, FRobotPendingCloudWrite> PendingCloudWrites;
	TSet<FString> TimedOutCloudWriteKeys;
	TMap<FString, FRobotPendingLocalWrites> PendingLocalWrites;
	TMap<FString, FRobotOfflineCloudWrite> OfflineCloudWrites;
	/** 启动时发现的跨重启待上传快照；完成云端三方比较前不能直接上传。 */
	TMap<FString, TArray<uint8>> PendingStartupCloudData;
	/** 尚未成功读取云端进行基线比较的槽位；本地继续保存，但云上传保持暂停。 */
	TSet<FString> UnreconciledCloudWriteKeys;
	TSet<FString> PendingCloudReconciliationReads;
	/** OSS 回调没有平台 RequestId；同进程超时后禁止同槽重发，直到迟到回调或人工确认。 */
	TSet<FString> AwaitingLateCloudReconciliationReads;
	TMap<FString, uint64> ActiveCloudReconciliationRequestIds;
	TMap<FString, uint64> NextCloudRequestIds;
	TMap<FString, TArray<FRobotCloudEnumerationRequest>> PendingCloudEnumerationRequests;
	/** 真冲突的云端分支；玩家选择前本地继续可玩，但该槽位禁止上传。 */
	TMap<FString, TArray<uint8>> PendingCloudConflictData;
	/** 本地 main/bak/tmp 同 revision 分歧的另一条完整分支。 */
	TMap<FString, TArray<uint8>> PendingSiblingConflictData;
	/** 玩家显式选择分支后，仅允许这一轮落盘穿过 RevisionConflictedSaveKeys。 */
	TSet<FString> AuthorizedConflictResolutionWriteKeys;
	TSet<FString> RevisionConflictedSaveKeys;
	TSet<FString> IdentityConflictedSaveKeys;
	/** 已切换到新存储代并等待后台写入成功的槽位；避免持续失败时反复归档和刷提示。 */
	TSet<FString> RecreatedStorageKeys;
	/** 业务已请求保存、但最新内存版本尚未成功落到本地权威文件的槽位。 */
	TSet<FString> DirtySaveKeys;
	/** 已被新档替换或生命周期失效的旧对象；拒绝迟到回调把旧对象重新放回缓存。 */
	TSet<TWeakObjectPtr<UBaseSaveGame>> RetiredSaveObjects;
	TMap<FString, FTimerHandle> DebouncedSaveTimers;
	TMap<FString, FUniqueNetIdRepl> DebouncedSaveUsers;
	float SaveDebounceSeconds = 0.25f;
	FTimerHandle OfflineCloudRetryTimer;
	TMap<FString, FTimerHandle> CloudReadTimeoutTimers;
	TMap<FString, FTimerHandle> CloudWriteTimeoutTimers;
	TMap<FString, FTimerHandle> CloudReconciliationTimeoutTimers;
	TMap<FString, FTimerHandle> CloudReconciliationRetryTimers;
	bool bIsDeinitializing = false;

	UPROPERTY()
	TMap<FString, TObjectPtr<UBaseSaveGame>> AllSaveGames;
};

template <typename T>
T* USaveGameSubsystem::GetSaveGame(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	return SaveId.IsValid() ? Cast<T>(AllSaveGames.FindRef(SaveId.ToCacheKey())) : nullptr;
}
