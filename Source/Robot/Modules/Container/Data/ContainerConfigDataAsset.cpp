#include "ContainerConfigDataAsset.h"

namespace
{
	template <typename T>
	bool FindValid(const UDataTable* Table, const FString& Id, T& Out, const TCHAR* Context)
	{
		if (!Table || Id.IsEmpty()) return false;
		const T* Row = Table->FindRow<T>(FName(*Id), Context, false);
		return Row && Row->Id == Id && Row->IsValid() && (Out = *Row, true);
	}

	template <typename T>
	bool ValidateTable(const UDataTable* Table, FString& OutError, const TCHAR* Context)
	{
		if (!Table || Table->GetRowNames().IsEmpty())
		{
			OutError = FString::Printf(TEXT("%s 配置表为空。"), Context);
			return false;
		}
		TSet<FString> Ids;
		for (const FName RowName : Table->GetRowNames())
		{
			const T* Row = Table->FindRow<T>(RowName, Context, false);
			FString Error;
			if (!Row || !Row->IsValid(&Error) || Row->Id != RowName.ToString() || Ids.Contains(Row->Id))
			{
				OutError = Error.IsEmpty() ? FString::Printf(TEXT("%s 行无效：%s。"), Context, *RowName.ToString()) : Error;
				return false;
			}
			Ids.Add(Row->Id);
		}
		return true;
	}
}

bool UContainerConfigDataAsset::GetTemplate(const FString& Id, FContainerTemplateConfig& OutConfig) const
{
	return FindValid(ContainerTemplates, Id, OutConfig, TEXT("GetContainerTemplate"));
}

bool UContainerConfigDataAsset::GetDungeon(const FString& Id, FDungeonConfig& OutConfig) const
{
	return FindValid(Dungeons, Id, OutConfig, TEXT("GetDungeon"));
}

bool UContainerConfigDataAsset::GetDungeonContainer(const FString& Id, FDungeonContainerConfig& OutConfig) const
{
	return FindValid(DungeonContainers, Id, OutConfig, TEXT("GetDungeonContainer"));
}

bool UContainerConfigDataAsset::GetRefreshTrigger(const FString& Id, FDungeonRefreshTriggerConfig& OutConfig) const
{
	return FindValid(RefreshTriggers, Id, OutConfig, TEXT("GetDungeonRefreshTrigger"));
}

bool UContainerConfigDataAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!ValidateTable<FContainerTemplateConfig>(ContainerTemplates, OutError, TEXT("容器模板"))
		|| !ValidateTable<FDungeonConfig>(Dungeons, OutError, TEXT("副本"))
		|| !ValidateTable<FDungeonContainerConfig>(DungeonContainers, OutError, TEXT("副本容器"))
		|| !ValidateTable<FDungeonRefreshTriggerConfig>(RefreshTriggers, OutError, TEXT("副本刷新触发盒")))
	{
		return false;
	}
	TSet<FString> ReferencedContainerIds;
	for (const FName RowName : Dungeons->GetRowNames())
	{
		const FDungeonConfig* Dungeon = Dungeons->FindRow<FDungeonConfig>(RowName, TEXT("ValidateDungeonReferences"), false);
		for (const FString& ContainerId : Dungeon->ContainerIds)
		{
			FDungeonContainerConfig Container;
			FContainerTemplateConfig Template;
			if (!GetDungeonContainer(ContainerId, Container) || Container.DungeonId != Dungeon->Id
				|| !GetTemplate(Container.TemplateId, Template) || ReferencedContainerIds.Contains(ContainerId))
			{
				OutError = FString::Printf(TEXT("副本容器引用无效：Dungeon=%s Container=%s。"), *Dungeon->Id, *ContainerId);
				return false;
			}
			ReferencedContainerIds.Add(ContainerId);
		}
	}
	if (ReferencedContainerIds.Num() != DungeonContainers->GetRowNames().Num())
	{
		OutError = TEXT("副本容器表存在未被副本表引用的配置行。");
		return false;
	}
	for (const FName RowName : RefreshTriggers->GetRowNames())
	{
		const FDungeonRefreshTriggerConfig* Trigger = RefreshTriggers->FindRow<FDungeonRefreshTriggerConfig>(
			RowName, TEXT("ValidateDungeonTriggerReferences"), false);
		FDungeonConfig Dungeon;
		if (!Trigger || !GetDungeon(Trigger->DungeonId, Dungeon))
		{
			OutError = FString::Printf(TEXT("副本刷新触发盒引用无效：%s。"), *RowName.ToString());
			return false;
		}
	}
	return true;
}
