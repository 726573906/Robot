#include "WorldRegistrySubsystem.h"

#include "Robot/Core/SaveGame/Tags/RobotSaveGameTags.h"
#include "Robot/Modules/World/SaveGame/WorldRegistrySaveGame.h"

void UWorldRegistrySubsystem::Req_LoadWorldRegistry()
{
	if (bLoaded)
	{
		OnWorldRegistryLoaded.Broadcast(true);
		return;
	}
	if (bLoadInProgress)
	{
		return;
	}
	bLoadInProgress = true;
	Server_LoadSaveGame(FUniqueNetIdRepl(), [this](const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* SaveGame)
	{
		FinishLoad(bSucceeded, bSaveNotFound, SaveGame);
	});
}

void UWorldRegistrySubsystem::FinishLoad(const bool bSucceeded, const bool bSaveNotFound, UBaseSaveGame* SaveGame)
{
	bLoadInProgress = false;
	RegisteredWorlds.Reset();
	if (const UWorldRegistrySaveGame* Registry = Cast<UWorldRegistrySaveGame>(SaveGame))
	{
		RegisteredWorlds = Registry->Worlds;
		bLoaded = true;
		OnWorldRegistryLoaded.Broadcast(true);
		return;
	}
	if (!bSucceeded && bSaveNotFound)
	{
		// 首次运行没有注册表属于正常情况；损坏文件必须隔离后停止，不能静默生成空表覆盖。
		InitSaveGame(FUniqueNetIdRepl());
		bLoaded = GetSaveGame<UWorldRegistrySaveGame>(FUniqueNetIdRepl()) != nullptr;
		OnWorldRegistryLoaded.Broadcast(bLoaded);
		return;
	}
	if (!bSucceeded)
	{
		QuarantineCorruptSave(FUniqueNetIdRepl());
		UE_LOG(LogTemp, Error, TEXT("世界注册表存档加载失败，已隔离损坏文件并停止加载，避免覆盖原数据。"));
	}
	bLoaded = false;
	OnWorldRegistryLoaded.Broadcast(false);
}

void UWorldRegistrySubsystem::Server_UpsertWorld(const FRobotWorldInfo& WorldInfo,
	const FRobotWriteSaveCallback& Callback)
{
	UWorldRegistrySaveGame* SaveGame = GetSaveGame<UWorldRegistrySaveGame>(FUniqueNetIdRepl());
	if (!bLoaded || !SaveGame)
	{
		if (Callback) Callback(false);
		return;
	}
	const TArray<FRobotWorldInfo> PreviousWorlds = SaveGame->Worlds;
	// 写入前保存内存快照，磁盘写入失败时恢复，避免列表显示未持久化数据。
	SaveGame->Worlds.RemoveAll([&WorldInfo](const FRobotWorldInfo& Existing)
	{
		return Existing.WorldId == WorldInfo.WorldId;
	});
	SaveGame->Worlds.Add(WorldInfo);
	SaveGame->Worlds.Sort([](const FRobotWorldInfo& Left, const FRobotWorldInfo& Right)
	{
		return Left.CreatedAtUnixSeconds < Right.CreatedAtUnixSeconds;
	});
	RegisteredWorlds = SaveGame->Worlds;
	const TWeakObjectPtr<UWorldRegistrySubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, PreviousWorlds, Callback](const bool bSucceeded)
	{
		if (UWorldRegistrySubsystem* Subsystem = WeakThis.Get())
		{
			if (!bSucceeded)
			{
				if (UWorldRegistrySaveGame* Current = Subsystem->GetSaveGame<UWorldRegistrySaveGame>(FUniqueNetIdRepl()))
				{
					Current->Worlds = PreviousWorlds;
				}
				Subsystem->RegisteredWorlds = PreviousWorlds;
			}
			Subsystem->OnWorldRegistrySaved.Broadcast(bSucceeded);
		}
		if (Callback) Callback(bSucceeded);
	});
}

void UWorldRegistrySubsystem::Server_RemoveWorld(const FString& WorldId,
	const FRobotWriteSaveCallback& Callback)
{
	UWorldRegistrySaveGame* SaveGame = GetSaveGame<UWorldRegistrySaveGame>(FUniqueNetIdRepl());
	if (!bLoaded || !SaveGame || WorldId.IsEmpty())
	{
		if (Callback) Callback(false);
		return;
	}
	const TArray<FRobotWorldInfo> PreviousWorlds = SaveGame->Worlds;
	// 删除同样采用快照回滚，确保内存注册表与磁盘状态始终一致。
	if (SaveGame->Worlds.RemoveAll([&WorldId](const FRobotWorldInfo& World)
	{
		return World.WorldId == WorldId;
	}) == 0)
	{
		if (Callback) Callback(false);
		return;
	}
	RegisteredWorlds = SaveGame->Worlds;
	const TWeakObjectPtr<UWorldRegistrySubsystem> WeakThis(this);
	Server_SaveSaveGame(FUniqueNetIdRepl(), SaveGame,
		[WeakThis, PreviousWorlds, Callback](const bool bSucceeded)
	{
		if (UWorldRegistrySubsystem* Subsystem = WeakThis.Get())
		{
			if (!bSucceeded)
			{
				if (UWorldRegistrySaveGame* Current = Subsystem->GetSaveGame<UWorldRegistrySaveGame>(FUniqueNetIdRepl()))
				{
					Current->Worlds = PreviousWorlds;
				}
				Subsystem->RegisteredWorlds = PreviousWorlds;
			}
			Subsystem->OnWorldRegistrySaved.Broadcast(bSucceeded);
		}
		if (Callback) Callback(bSucceeded);
	});
}

FString UWorldRegistrySubsystem::GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const
{
	return TEXT("Service_WorldRegistry");
}

ERobotSaveScope UWorldRegistrySubsystem::GetSaveScope(const FUniqueNetIdRepl& UserId) const
{
	return ERobotSaveScope::World;
}

FString UWorldRegistrySubsystem::GetSlotName() const
{
	return RobotSaveGameTags::GetTagString(RobotSaveGameTags::SaveGame_Service_WorldRegistry);
}

TSubclassOf<UBaseSaveGame> UWorldRegistrySubsystem::GetSaveGameClass()
{
	return UWorldRegistrySaveGame::StaticClass();
}
