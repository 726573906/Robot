#include "SaveGamePersistenceRules.h"

#include "Misc/Crc.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace
{
	constexpr uint32 RobotCloudStateMagic = 0x53544252; // RBTS
	constexpr uint16 RobotCloudStateVersion = 2;
	constexpr int32 RobotMaximumBranchBytes = 64 * 1024 * 1024;
	constexpr int32 RobotMaximumStateBytes = RobotMaximumBranchBytes * 2 + 4096;
}

namespace RobotSavePersistenceRules
{
	uint32 CalculateChecksum(const TArray<uint8>& Payload)
	{
		return Payload.IsEmpty() ? 0u : FCrc::MemCrc32(Payload.GetData(), Payload.Num());
	}

	bool AreBranchesIdentical(const TArray<uint8>& Left, const TArray<uint8>& Right)
	{
		return Left == Right;
	}

	ECloudReadOutcome ClassifyCloudReadOutcome(const bool bCallbackSucceeded,
		const bool bContentsAvailable, const bool bFileListed)
	{
		if (bCallbackSucceeded && bContentsAvailable)
		{
			return ECloudReadOutcome::Success;
		}
		if (!bFileListed && !bContentsAvailable)
		{
			return ECloudReadOutcome::NotFound;
		}
		return ECloudReadOutcome::NetworkFailure;
	}

	ESaveCloudSyncState NextStateAfterRead(const ECloudReadOutcome Outcome,
		const bool bLocalChanged, const bool bCloudChanged)
	{
		switch (Outcome)
		{
		case ECloudReadOutcome::NotFound:
			return bLocalChanged ? ESaveCloudSyncState::Uploading : ESaveCloudSyncState::Idle;
		case ECloudReadOutcome::Success:
			if (bLocalChanged && bCloudChanged)
			{
				return ESaveCloudSyncState::ConflictPending;
			}
			return bLocalChanged ? ESaveCloudSyncState::Uploading : ESaveCloudSyncState::Idle;
		default:
			return ESaveCloudSyncState::BackoffRetry;
		}
	}

	ESaveCloudSyncState NextStateAfterUpload(const bool bSucceeded, const bool bHasQueuedWrite)
	{
		if (!bSucceeded)
		{
			return ESaveCloudSyncState::BackoffRetry;
		}
		return bHasQueuedWrite ? ESaveCloudSyncState::Uploading : ESaveCloudSyncState::Idle;
	}

	int64 GetBackoffSeconds(const int32 RetryCount)
	{
		const int32 Clamped = FMath::Clamp(RetryCount, 0, 10);
		return FMath::Min<int64>(300, 5ll * (1ll << Clamped));
	}

	bool SerializeSnapshot(const FRobotCloudSyncSnapshot& Snapshot, TArray<uint8>& OutData)
	{
		OutData.Reset();
		if (Snapshot.Data.Num() > RobotMaximumBranchBytes
			|| Snapshot.SecondaryData.Num() > RobotMaximumBranchBytes)
		{
			return false;
		}
		uint32 Magic = RobotCloudStateMagic;
		uint16 Version = RobotCloudStateVersion;
		uint8 State = static_cast<uint8>(Snapshot.State);
		uint8 Outcome = static_cast<uint8>(Snapshot.LastReadOutcome);
		uint16 Reserved = 0;
		int32 DataSize = Snapshot.Data.Num();
		FMemoryWriter Writer(OutData, true);
		Writer << Magic;
		Writer << Version;
		Writer << State;
		Writer << Outcome;
		Writer << Reserved;
		Writer << const_cast<uint64&>(Snapshot.RequestId);
		Writer << const_cast<uint64&>(Snapshot.StateRevision);
		Writer << const_cast<int32&>(Snapshot.RetryCount);
		Writer << const_cast<int64&>(Snapshot.NextRetryUnixSeconds);
		Writer << DataSize;
		if (DataSize > 0)
		{
			Writer.Serialize(const_cast<uint8*>(Snapshot.Data.GetData()), DataSize);
		}
		int32 SecondaryDataSize = Snapshot.SecondaryData.Num();
		Writer << SecondaryDataSize;
		if (SecondaryDataSize > 0)
		{
			Writer.Serialize(const_cast<uint8*>(Snapshot.SecondaryData.GetData()), SecondaryDataSize);
		}
		// 状态、代次、退避时间和两个分支必须作为一个整体校验，不能只校验 payload。
		const uint32 Checksum = OutData.IsEmpty() ? 0u : FCrc::MemCrc32(OutData.GetData(), OutData.Num());
		uint32 MutableChecksum = Checksum;
		Writer << MutableChecksum;
		return !Writer.IsError();
	}

	bool DeserializeSnapshot(const TArray<uint8>& Data, FRobotCloudSyncSnapshot& OutSnapshot)
	{
		OutSnapshot = FRobotCloudSyncSnapshot();
		if (Data.IsEmpty() || Data.Num() > RobotMaximumStateBytes)
		{
			return false;
		}
		FMemoryReader Reader(Data, true);
		uint32 Magic = 0;
		uint16 Version = 0;
		uint8 State = 0;
		uint8 Outcome = 0;
		uint16 Reserved = 0;
		uint64 RequestId = 0;
		uint64 StateRevision = 0;
		int32 RetryCount = 0;
		int64 NextRetryUnixSeconds = 0;
		int32 DataSize = 0;
		Reader << Magic;
		Reader << Version;
		Reader << State;
		Reader << Outcome;
		Reader << Reserved;
		Reader << RequestId;
		if (Version >= 2)
		{
			Reader << StateRevision;
		}
		else
		{
			StateRevision = RequestId;
		}
		Reader << RetryCount;
		Reader << NextRetryUnixSeconds;
		Reader << DataSize;
		if (Reader.IsError() || Magic != RobotCloudStateMagic || (Version != 1 && Version != RobotCloudStateVersion)
			|| State > static_cast<uint8>(ESaveCloudSyncState::ConflictPending)
			|| Outcome > static_cast<uint8>(ECloudReadOutcome::ServiceUnavailable)
			|| RetryCount < 0 || NextRetryUnixSeconds < 0 || DataSize < 0
			|| DataSize > RobotMaximumBranchBytes)
		{
			return false;
		}
		OutSnapshot.Data.SetNumUninitialized(DataSize);
		if (DataSize > 0)
		{
			Reader.Serialize(OutSnapshot.Data.GetData(), DataSize);
		}
		int32 SecondaryDataSize = 0;
		Reader << SecondaryDataSize;
		if (Reader.IsError() || SecondaryDataSize < 0 || SecondaryDataSize > RobotMaximumBranchBytes)
		{
			return false;
		}
		OutSnapshot.SecondaryData.SetNumUninitialized(SecondaryDataSize);
		if (SecondaryDataSize > 0)
		{
			Reader.Serialize(OutSnapshot.SecondaryData.GetData(), SecondaryDataSize);
		}
		uint32 StoredChecksum = 0;
		Reader << StoredChecksum;
		const int32 ChecksummedSize = Data.Num() - static_cast<int32>(sizeof(uint32));
		const uint32 CalculatedChecksum = ChecksummedSize > 0
			? FCrc::MemCrc32(Data.GetData(), ChecksummedSize) : 0u;
		if (Reader.IsError() || Reader.Tell() != Reader.TotalSize()
			|| StoredChecksum != CalculatedChecksum)
		{
			OutSnapshot = FRobotCloudSyncSnapshot();
			return false;
		}
		OutSnapshot.State = static_cast<ESaveCloudSyncState>(State);
		OutSnapshot.LastReadOutcome = static_cast<ECloudReadOutcome>(Outcome);
		OutSnapshot.RequestId = RequestId;
		OutSnapshot.StateRevision = StateRevision;
		OutSnapshot.RetryCount = RetryCount;
		OutSnapshot.NextRetryUnixSeconds = NextRetryUnixSeconds;
		return true;
	}
}

