#include "BaseSaveGame.h"

#include "Kismet/GameplayStatics.h"
#include "Misc/SecureHash.h"
#include "UObject/UObjectGlobals.h"

FString UBaseSaveGame::CalculateIntegrityHash() const
{
	// 使用引擎自己的 SaveGameToMemory，避免自行定义跨平台二进制格式；
	// DuplicateObject 后清空 Hash，保证 Hash 不会把自己递归计算进去。
	UBaseSaveGame* Snapshot = DuplicateObject<UBaseSaveGame>(this, GetTransientPackage());
	if (!Snapshot)
	{
		return FString();
	}

	Snapshot->IntegrityHash.Reset();
	TArray<uint8> Bytes;
	if (!UGameplayStatics::SaveGameToMemory(Snapshot, Bytes) || Bytes.IsEmpty())
	{
		return FString();
	}
	return FMD5::HashBytes(Bytes.GetData(), Bytes.Num());
}

bool UBaseSaveGame::RefreshIntegrityHash()
{
	IntegrityHash = CalculateIntegrityHash();
	return !IntegrityHash.IsEmpty();
}

bool UBaseSaveGame::HasValidIntegrityHash() const
{
	return !IntegrityHash.IsEmpty() && IntegrityHash == CalculateIntegrityHash();
}
