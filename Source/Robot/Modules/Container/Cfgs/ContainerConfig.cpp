#include "ContainerConfig.h"

namespace
{
	bool ValidId(const FString& Id) { return !Id.IsEmpty(); }
}

bool FContainerTemplateConfig::IsValid(FString* OutError) const
{
	if (OutError) OutError->Reset();
	if (!ValidId(Id) || ItemType.IsNone() || MinItems < 0 || MaxItems < 0 || LootRareValue < 0)
	{
		if (OutError) *OutError = TEXT("容器模板配置无效。");
		return false;
	}
	return true;
}

bool FDungeonConfig::IsValid(FString* OutError) const
{
	if (OutError) OutError->Reset();
	TSet<FString> Used;
	if (!ValidId(Id) || ContainerIds.IsEmpty())
	{
		if (OutError) *OutError = TEXT("副本 Id 或容器列表无效。");
		return false;
	}
	for (const FString& ContainerId : ContainerIds)
	{
		if (!ValidId(ContainerId) || Used.Contains(ContainerId))
		{
			if (OutError) *OutError = TEXT("副本容器 ID 为空或重复。");
			return false;
		}
		Used.Add(ContainerId);
	}
	return true;
}

bool FDungeonContainerConfig::IsValid(FString* OutError) const
{
	if (OutError) OutError->Reset();
	if (!ValidId(Id) || !ValidId(DungeonId) || !ValidId(TemplateId)
		|| RefreshProbability < 1 || RefreshProbability > 10)
	{
		if (OutError) *OutError = TEXT("副本容器配置无效。");
		return false;
	}
	return true;
}

bool FDungeonRefreshTriggerConfig::IsValid(FString* OutError) const
{
	if (OutError) OutError->Reset();
	if (!ValidId(Id) || !ValidId(DungeonId))
	{
		if (OutError) *OutError = TEXT("副本刷新触发盒配置无效。");
		return false;
	}
	return true;
}
