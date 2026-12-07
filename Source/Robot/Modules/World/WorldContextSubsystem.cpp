#include "WorldContextSubsystem.h"

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

void UWorldContextSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	FString CommandLineWorldId;
	if (FParse::Value(FCommandLine::Get(), TEXT("WorldSaveId="), CommandLineWorldId))
	{
		Server_SetWorldSaveNamespace(CommandLineWorldId);
	}
	else if (IsRunningDedicatedServer())
	{
		UE_LOG(LogTemp, Error,
			TEXT("独立服务器缺少 -WorldSaveId=<稳定世界ID>；配置前拒绝读取世界存档。"));
	}
}

bool UWorldContextSubsystem::SetCurrentWorld(const FRobotWorldInfo& WorldInfo)
{
	FGuid ParsedWorldId;
	if (!FGuid::Parse(WorldInfo.WorldId, ParsedWorldId))
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝设置无效世界上下文：WorldId 必须是 GUID。"));
		return false;
	}
	if (bWorldSaveNamespaceLocked && CurrentWorld.WorldId != WorldInfo.WorldId)
	{
		if (CurrentWorld.WorldId.IsEmpty() && LockedWorldSaveNamespace ==
			FPaths::MakeValidFileName(WorldInfo.WorldId))
		{
			CurrentWorld = WorldInfo;
			return true;
		}
		UE_LOG(LogTemp, Error, TEXT("世界存档命名空间已冻结，拒绝从 %s 切换到 %s。"),
			*CurrentWorld.WorldId, *WorldInfo.WorldId);
		return false;
	}
	CurrentWorld = WorldInfo;
	return true;
}

void UWorldContextSubsystem::ClearCurrentWorld()
{
	CurrentWorld = FRobotWorldInfo();
	WorldSaveNamespaceOverride.Reset();
	LockedWorldSaveNamespace.Reset();
	bWorldSaveNamespaceLocked = false;
	bLoggedMissingDedicatedWorldSaveId = false;
}

FString UWorldContextSubsystem::GetWorldSaveNamespace() const
{
	if (bWorldSaveNamespaceLocked)
	{
		return LockedWorldSaveNamespace;
	}
	if (IsRunningDedicatedServer() && WorldSaveNamespaceOverride.IsEmpty())
	{
		if (!bLoggedMissingDedicatedWorldSaveId)
		{
			bLoggedMissingDedicatedWorldSaveId = true;
			UE_LOG(LogTemp, Error,
				TEXT("拒绝解析 Dedicated Server 世界存档命名空间：缺少 WorldSaveId。"));
		}
		return FString();
	}
	const FString StableId = WorldSaveNamespaceOverride.IsEmpty()
		? CurrentWorld.WorldId : WorldSaveNamespaceOverride;
	FGuid ParsedId;
	if (StableId.IsEmpty() || (!FGuid::Parse(StableId, ParsedId)
		&& WorldSaveNamespaceOverride.IsEmpty()))
	{
		return FString();
	}
	// 第一次成功解析后冻结目录名，运行中的所有世界子系统只能使用这一命名空间。
	LockedWorldSaveNamespace = FPaths::MakeValidFileName(StableId);
	bWorldSaveNamespaceLocked = !LockedWorldSaveNamespace.IsEmpty();
	return LockedWorldSaveNamespace;
}

void UWorldContextSubsystem::Server_SetWorldSaveNamespace(const FString& InNamespace)
{
	if (GetWorld() && GetWorld()->GetNetMode() == NM_Client)
	{
		return;
	}
	FGuid ParsedWorldId;
	if (!FGuid::Parse(InNamespace.TrimStartAndEnd(), ParsedWorldId))
	{
		UE_LOG(LogTemp, Error, TEXT("拒绝无效世界存档 ID：世界 ID 必须是 GUID。"));
		return;
	}
	const FString Sanitized = FPaths::MakeValidFileName(
		ParsedWorldId.ToString(EGuidFormats::DigitsWithHyphens));
	if (bWorldSaveNamespaceLocked)
	{
		if (LockedWorldSaveNamespace != Sanitized)
		{
			UE_LOG(LogTemp, Error, TEXT("世界存档命名空间已冻结为 %s，拒绝切换到 %s。"),
				*LockedWorldSaveNamespace, *Sanitized);
		}
		return;
	}
	WorldSaveNamespaceOverride = Sanitized;
	bLoggedMissingDedicatedWorldSaveId = false;
}
