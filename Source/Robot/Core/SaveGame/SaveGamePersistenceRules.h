#pragma once

#include "CoreMinimal.h"

/**
 * 存档文件健康度。任何只有头部信息、没有全文校验和与反序列化结果的文件，
 * 都不能进入 Revision 比较。损坏文件只能隔离，不能删除，也不能阻塞后续流程。
 */
enum class ESaveIntegrity : uint8
{
	Valid,
	Corrupt,
	Unreadable,
	Missing,
	ConflictSibling
};

/** 云端读操作的业务结果；平台回调失败不能直接等价于云端为空。 */
enum class ECloudReadOutcome : uint8
{
	Success,
	NotFound,
	NetworkFailure,
	PermissionFailure,
	ServiceUnavailable
};

/** 跨重启保存的云同步节点。文件内容仍然是本地权威分支。 */
enum class ESaveCloudSyncState : uint8
{
	Idle,
	Uploading,
	Reconciling,
	BackoffRetry,
	ReconcileTimeout,
	ConflictPending
};

struct FRobotCloudSyncSnapshot
{
	ESaveCloudSyncState State = ESaveCloudSyncState::Idle;
	ECloudReadOutcome LastReadOutcome = ECloudReadOutcome::Success;
	uint64 RequestId = 0;
	uint64 StateRevision = 0;
	int32 RetryCount = 0;
	int64 NextRetryUnixSeconds = 0;
	TArray<uint8> Data;
	/** ConflictPending 时保存另一条完整分支；正常状态为空。 */
	TArray<uint8> SecondaryData;
};

namespace RobotSavePersistenceRules
{
	/** 纯函数：统一使用同一套 payload checksum 算法。 */
	ROBOT_API uint32 CalculateChecksum(const TArray<uint8>& Payload);

	/** 纯函数：只有完整候选内容相同才可以认为两个分支相同。 */
	ROBOT_API bool AreBranchesIdentical(const TArray<uint8>& Left, const TArray<uint8>& Right);

	/** 纯函数：平台列表中没有文件时才允许把读失败归类为 NotFound。 */
	ROBOT_API ECloudReadOutcome ClassifyCloudReadOutcome(bool bCallbackSucceeded,
		bool bContentsAvailable, bool bFileListed);

	/** 纯函数：所有状态迁移必须经过这里，避免散落 bool/Set 互相覆盖。 */
	ROBOT_API ESaveCloudSyncState NextStateAfterRead(ECloudReadOutcome Outcome,
		bool bLocalChanged, bool bCloudChanged);

	ROBOT_API ESaveCloudSyncState NextStateAfterUpload(bool bSucceeded, bool bHasQueuedWrite);

	/** 纯函数：指数退避，避免云端故障时每 5 秒无边界打请求。 */
	ROBOT_API int64 GetBackoffSeconds(int32 RetryCount);

	/** 纯函数：状态快照的二进制序列化，不依赖 UWorld/GameInstance。 */
	ROBOT_API bool SerializeSnapshot(const FRobotCloudSyncSnapshot& Snapshot, TArray<uint8>& OutData);
	ROBOT_API bool DeserializeSnapshot(const TArray<uint8>& Data, FRobotCloudSyncSnapshot& OutSnapshot);
}
