#include "WorldBuildingConfigDataAsset.h"

void UWorldBuildingConfigDataAsset::GetConfigs(TArray<FWorldBuildingConfig>& OutConfigs) const
{
	OutConfigs.Reset();
	if (!ConfigTable) return;
	for (const FName RowName : ConfigTable->GetRowNames())
	{
		if (const FWorldBuildingConfig* Config = ConfigTable->FindRow<FWorldBuildingConfig>(RowName, TEXT("GetWorldBuildingConfigs"), false))
		{
			if (Config->IsValid() && Config->Key.Equals(RowName.ToString(), ESearchCase::CaseSensitive)) OutConfigs.Add(*Config);
		}
	}
}

bool UWorldBuildingConfigDataAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!ConfigTable) { OutError = TEXT("系统建筑配置表未配置。"); return false; }
	TSet<FString> Keys;
	for (const FName RowName : ConfigTable->GetRowNames())
	{
		const FWorldBuildingConfig* Config = ConfigTable->FindRow<FWorldBuildingConfig>(RowName, TEXT("ValidateWorldBuildingConfiguration"), false);
		if (!Config || !Config->IsValid() || !Config->Key.Equals(RowName.ToString(), ESearchCase::CaseSensitive)
			|| Keys.Contains(Config->Key))
		{
			OutError = FString::Printf(TEXT("系统建筑配置行无效或 Key 重复：%s。"), *RowName.ToString());
			return false;
		}
		Keys.Add(Config->Key);
	}
	return true;
}
