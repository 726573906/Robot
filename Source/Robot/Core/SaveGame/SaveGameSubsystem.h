
#pragma once

#include "CoreMinimal.h"
#include "BaseSaveGame.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "SaveGameSubsystem.generated.h"

class IOnlineSubsystem;
class IOnlineUserCloud;
class ULocalPlayer;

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
};

struct FRobotSaveCandidate
{
	UBaseSaveGame* SaveGame = nullptr;
	TArray<uint8> SerializedData;
	int64 Revision = 0;
	int64 SavedAtUnixSeconds = 0;
	bool bValid = false;
	bool bLegacyFormat = false;
};

struct FRobotLocalWriteRequest
{
	FUniqueNetIdRepl UserId;
	FString SlotName;
	TArray<uint8> Data;
	int64 ExpectedBaseRevision = 0;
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
};

UCLASS()
class ROBOT_API USaveGameSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Deinitialize() override;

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
	void InitSaveGame(const FUniqueNetIdRepl& UserId);
	/** 加载失败时区分首次运行与损坏文件；返回是否可继续使用存档。 */
	bool EnsureSaveGameAfterLoad(const FUniqueNetIdRepl& UserId, bool bSucceeded, bool bSaveNotFound);
	virtual void Init(const FUniqueNetIdRepl& UserId);

private:
	void OnLoadGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName);
	void OnSaveGameComplete(bool bWasSuccessful, const FUniqueNetId& UserId, const FString& FileName);
	void LoadLocalSave(const FUniqueNetIdRepl& UserId, const FString& SlotName, const FString& Key,
		const FRobotSaveCandidate* CloudCandidate = nullptr, bool bCloudFileFound = false);
	void FinishLoad(const FString& Key, bool bWasSuccessful, bool bSaveNotFound, UBaseSaveGame* SaveGame);
	bool BuildSaveData(UBaseSaveGame* SaveGame, TArray<uint8>& OutData) const;
	FRobotSaveCandidate ParseSaveData(const TArray<uint8>& Data) const;
	bool MigrateAndValidateSave(UBaseSaveGame* SaveGame) const;
	FRobotSaveCandidate LoadLocalCandidate(const FUniqueNetIdRepl& UserId, const FString& SlotName) const;
	static bool IsCandidateNewer(const FRobotSaveCandidate& Candidate, const FRobotSaveCandidate& Other);
	bool SaveLocalData(const FUniqueNetIdRepl& UserId, const FString& SlotName, const TArray<uint8>& Data) const;
	void QueueLocalWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, TArray<uint8>&& Data,
		int64 ExpectedBaseRevision, FRobotLocalWriteCallback Completion);
	void StartLocalWrite(const FString& Key);
	void FinishLocalWrite(const FString& Key, bool bSucceeded, bool bRevisionConflict);
	static bool WriteLocalDataToPath(const FString& Path, const FString& BackupPath, const TArray<uint8>& Data,
		int64 ExpectedBaseRevision, bool bCheckRevision, bool& bOutRevisionConflict);
	void QueueDebouncedSave(const FUniqueNetIdRepl& UserId);
	void QueueCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, TArray<uint8>&& Data, bool bLocalBackupSucceeded, const FRobotWriteSaveCallback& Callback);
	void StartCloudWrite(const FString& Key);
	void FinishCloudWrite(const FString& Key, bool bCloudSucceeded);
	void HandleCloudWriteTimeout(const FString& Key);
	void ScheduleTimedOutCloudWriteRelease(const FString& Key);
	void CacheOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName, const TArray<uint8>& Data);
	void FlushOfflineCloudWrites();
	bool LoadPersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		TArray<uint8>& OutData);
	bool PersistOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName,
		const TArray<uint8>& Data) const;
	void RemovePersistedOfflineCloudWrite(const FUniqueNetIdRepl& UserId, const FString& SlotName) const;

	IOnlineSubsystem* GetCloudSubsystem() const;
	TSharedPtr<IOnlineUserCloud, ESPMode::ThreadSafe> GetCloudInterface() const;
	bool CanUseCloudForUser(const FUniqueNetIdRepl& UserId) const;
	bool ShouldUseCloudForUser(const FUniqueNetIdRepl& UserId) const;
	void EnsureCloudDelegates();
	void ClearCloudDelegates();

	FString GetSavePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	FString GetPreviousPlayerSavePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	FString GetLegacySavePath(const FString& SlotName) const;
	FString GetBackupSavePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	FString GetOfflineCloudWritePath(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	FString GetUserIdSlotName(const FString& SlotName, const FUniqueNetIdRepl& UserId) const;
	static FString GetSaveOwnerFolder(const FRobotSaveId& SaveId);

	FDelegateHandle OnLoadGameCompleteDelegateHandle;
	FDelegateHandle OnSaveGameCompleteDelegateHandle;
	TMap<FString, TArray<FRobotLoadSaveCallback>> LoadHandlers;
	TMap<FString, TArray<FRobotLoadSaveDetailedCallback>> DetailedLoadHandlers;
	TMap<FString, FRobotPendingCloudWrite> PendingCloudWrites;
	TSet<FString> TimedOutCloudWriteKeys;
	TMap<FString, FRobotPendingLocalWrites> PendingLocalWrites;
	TMap<FString, FRobotOfflineCloudWrite> OfflineCloudWrites;
	TSet<FString> RevisionConflictedSaveKeys;
	TMap<FString, FTimerHandle> DebouncedSaveTimers;
	float SaveDebounceSeconds = 0.25f;
	FTimerHandle OfflineCloudRetryTimer;
	TMap<FString, FTimerHandle> CloudReadTimeoutTimers;
	TMap<FString, FTimerHandle> CloudWriteTimeoutTimers;
	TMap<FString, FTimerHandle> CloudTimeoutReleaseTimers;

	UPROPERTY()
	TMap<FString, TObjectPtr<UBaseSaveGame>> AllSaveGames;
};

template <typename T>
T* USaveGameSubsystem::GetSaveGame(const FUniqueNetIdRepl& UserId)
{
	const FRobotSaveId SaveId = ResolveSaveId(UserId);
	return SaveId.IsValid() ? Cast<T>(AllSaveGames.FindRef(SaveId.ToCacheKey())) : nullptr;
}
