#include "GarbagePileConfigDataAsset.h"

bool UGarbagePileConfigDataAsset::GetConfig(const FString& Id, FGarbagePileConfig& OutConfig) const
{
	if (!GarbagePileConfigs || Id.IsEmpty()) return false;
	const FGarbagePileConfig* Config = GarbagePileConfigs->FindRow<FGarbagePileConfig>(FName(*Id), TEXT("GetGarbagePileConfig"), false);
	return Config && Config->Id == Id && Config->IsValid() ? (OutConfig = *Config, true) : false;
}

bool UGarbagePileConfigDataAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!GarbagePileConfigs || GarbagePileConfigs->GetRowNames().IsEmpty())
	{
		OutError = TEXT("垃圾堆配置表为空。");
		return false;
	}
	TSet<FString> Ids;
	for (const FName RowName : GarbagePileConfigs->GetRowNames())
	{
		const FGarbagePileConfig* Config = GarbagePileConfigs->FindRow<FGarbagePileConfig>(RowName, TEXT("ValidateGarbagePileConfig"), false);
		FString Error;
		if (!Config || !Config->Id.Equals(RowName.ToString(), ESearchCase::CaseSensitive) || !Config->IsValid(&Error)
			|| Ids.Contains(Config->Id))
		{
			OutError = Error.IsEmpty() ? FString::Printf(TEXT("垃圾堆配置行无效：%s。"), *RowName.ToString()) : Error;
			return false;
		}
		Ids.Add(Config->Id);
	}
	return true;
}
