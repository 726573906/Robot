// Fill out your copyright notice in the Description page of Project Settings.

#include "TalentTreeConfigDataAsset.h"

#include "Robot/Modules/Items/Data/IdCount.h"
#include "Robot/Modules/TalentTree/Tags/RobotTalentTreeNode.h"
#include "Robot/Core/Character/Attribute/AttributeContainer.h"
#include "Robot/Modules/TalentTree/Tags/TalentFunctionTags.h"

bool UTalentTreeConfigDataAsset::GetConfigByKey(const FString& Key, FTalentTreeConfig& OutConfig) const
{
	OutConfig = FTalentTreeConfig();
	if (!TalentTreeConfigTable || Key.IsEmpty())
	{
		return false;
	}
	if (const FTalentTreeConfig* Config = TalentTreeConfigTable->FindRow<FTalentTreeConfig>(FName(*Key), TEXT("TalentTree.GetConfigByKey")))
	{
		if (Config->Key == Key)
		{
			OutConfig = *Config;
			return true;
		}
	}
	return false;
}

bool UTalentTreeConfigDataAsset::GetConfigByNodeAndLevel(const FGameplayTag& Node, const int32 Level,
	FTalentTreeConfig& OutConfig) const
{
	OutConfig = FTalentTreeConfig();
	if (!TalentTreeConfigTable || !Node.IsValid() || Level < 0)
	{
		return false;
	}
	for (const FName& RowName : TalentTreeConfigTable->GetRowNames())
	{
		if (const FTalentTreeConfig* Config = TalentTreeConfigTable->FindRow<FTalentTreeConfig>(RowName,
			TEXT("TalentTree.GetConfigByNodeAndLevel")))
		{
			if (Config->Node == Node && Config->Level == Level && Config->Key == RowName.ToString())
			{
				OutConfig = *Config;
				return true;
			}
		}
	}
	return false;
}

bool UTalentTreeConfigDataAsset::GetAllConfigs(TArray<FTalentTreeConfig>& OutConfigs) const
{
	OutConfigs.Reset();
	if (!TalentTreeConfigTable)
	{
		return false;
	}
	for (const FName& RowName : TalentTreeConfigTable->GetRowNames())
	{
		if (const FTalentTreeConfig* Config = TalentTreeConfigTable->FindRow<FTalentTreeConfig>(RowName,
			TEXT("TalentTree.GetAllConfigs")))
		{
			OutConfigs.Add(*Config);
		}
	}
	return !OutConfigs.IsEmpty();
}

bool UTalentTreeConfigDataAsset::ValidateConfigTable(FString& OutError) const
{
	OutError.Reset();
	TArray<FTalentTreeConfig> Configs;
	if (!GetAllConfigs(Configs))
	{
		OutError = TEXT("天赋树配置表为空");
		return false;
	}
	TSet<FString> Keys;
	TSet<FString> NodeLevels;
	TMap<FGameplayTag, TSet<int32>> LevelsByNode;
	TMap<FGameplayTag, FGameplayTag> FunctionByNode;
	TMap<FGameplayTag, FGameplayTag> TargetAttributeByNode;
	for (const FName& RowName : TalentTreeConfigTable->GetRowNames())
	{
		if (const FTalentTreeConfig* Config = TalentTreeConfigTable->FindRow<FTalentTreeConfig>(RowName,
			TEXT("TalentTree.ValidateConfigTable.RowName")))
		{
			if (Config->Key != RowName.ToString())
			{
				OutError = FString::Printf(TEXT("天赋配置 RowName 必须等于 Key：RowName=%s，Key=%s"),
					*RowName.ToString(), *Config->Key);
				return false;
			}
		}
	}

	for (const FTalentTreeConfig& Config : Configs)
	{
		if (Config.Key.IsEmpty() || !RobotTalentTreeNode::IsTalentTreeNode(Config.Node)
			|| Config.Level < 0 || Keys.Contains(Config.Key)
			|| !FMath::IsFinite(Config.TalentItemDropProbability)
			|| Config.TalentItemDropProbability < 0.0f || Config.TalentItemDropProbability > 1.0f)
		{
			OutError = FString::Printf(TEXT("天赋配置 Key、Node、Level 无效或重复：%s"), *Config.Key);
			return false;
		}
		Keys.Add(Config.Key);
		const FString NodeLevel = FString::Printf(TEXT("%s|%d"), *Config.Node.ToString(), Config.Level);
		if (NodeLevels.Contains(NodeLevel))
		{
			OutError = FString::Printf(TEXT("天赋节点等级重复：%s"), *NodeLevel);
			return false;
		}
		NodeLevels.Add(NodeLevel);
		LevelsByNode.FindOrAdd(Config.Node).Add(Config.Level);
		if (!Config.FunctionType.IsValid())
		{
			OutError = FString::Printf(TEXT("天赋功能类型不能为空：%s"), *Config.Key);
			return false;
		}
		if (!TalentFunctionTags::IsTalentFunction(Config.FunctionType)
			|| !FMath::IsFinite(Config.LevelValue) || Config.LevelValue < 0.0f)
		{
			OutError = FString::Printf(TEXT("天赋功能和值无效：%s"), *Config.Key);
			return false;
		}
		FGameplayTag& ExistingFunction = FunctionByNode.FindOrAdd(Config.Node);
		if (ExistingFunction.IsValid() && ExistingFunction != Config.FunctionType)
		{
			OutError = FString::Printf(TEXT("同一天赋节点的功能类型必须一致：%s"), *Config.Node.ToString());
			return false;
		}
		ExistingFunction = Config.FunctionType;
		const bool bBaseAttribute = Config.FunctionType == TalentFunctionTags::BaseAttribute;
		if (bBaseAttribute != Config.TargetAttribute.IsValid()
			|| (bBaseAttribute && (!Config.TargetAttribute.ToString().StartsWith(TEXT("XAttrKey."))
				|| UAttributeContainer::IsDerivedAttribute(Config.TargetAttribute))))
		{
			OutError = FString::Printf(TEXT("天赋基础属性目标无效：%s"), *Config.Key);
			return false;
		}
		if (bBaseAttribute)
		{
			FGameplayTag& ExistingTarget = TargetAttributeByNode.FindOrAdd(Config.Node);
			if (ExistingTarget.IsValid() && ExistingTarget != Config.TargetAttribute)
			{
				OutError = FString::Printf(TEXT("同一基础属性天赋节点的目标属性必须一致：%s"),
					*Config.Node.ToString());
				return false;
			}
			ExistingTarget = Config.TargetAttribute;
		}
		const bool bRequiresInteger = Config.FunctionType == TalentFunctionTags::CoreSlots
			|| Config.FunctionType == TalentFunctionTags::InventorySlots
			|| Config.FunctionType == TalentFunctionTags::DataParsingLevel;
		if (bRequiresInteger && !FMath::IsNearlyEqual(Config.LevelValue, FMath::RoundToFloat(Config.LevelValue)))
		{
			OutError = FString::Printf(TEXT("离散天赋功能的等级数值必须是整数：%s"), *Config.Key);
			return false;
		}
		TArray<FIdCount> Costs;
		if (!Config.ParseNeedItems(Costs))
		{
			OutError = FString::Printf(TEXT("天赋消耗配置无效：%s"), *Config.Key);
			return false;
		}
	}
	for (const TPair<FGameplayTag, TSet<int32>>& Pair : LevelsByNode)
	{
		if (!Pair.Value.Contains(0))
		{
			OutError = FString::Printf(TEXT("天赋节点必须从 0 级开始：%s"), *Pair.Key.ToString());
			return false;
		}
		for (int32 Level = 0; Level < Pair.Value.Num(); ++Level)
		{
			if (!Pair.Value.Contains(Level))
			{
				OutError = FString::Printf(TEXT("天赋节点等级必须连续（0 到 n）：%s 缺少 %d 级"),
					*Pair.Key.ToString(), Level);
				return false;
			}
		}
	}

	for (const FTalentTreeConfig& Config : Configs)
	{
		for (const FString& UnlockId : Config.UnlockId)
		{
			if (UnlockId.IsEmpty())
			{
				OutError = FString::Printf(TEXT("天赋 UnlockId 为空：%s"), *Config.Key);
				return false;
			}
			const bool bReferencesConfig = Configs.ContainsByPredicate(
				[&UnlockId](const FTalentTreeConfig& Candidate)
				{
					return Candidate.Key == UnlockId || Candidate.Node.ToString() == UnlockId;
				});
			if (!bReferencesConfig)
			{
				OutError = FString::Printf(TEXT("天赋 UnlockId 未指向有效 Key 或 Node：%s -> %s"),
					*Config.Key, *UnlockId);
				return false;
			}
		}
	}
	return true;
}

