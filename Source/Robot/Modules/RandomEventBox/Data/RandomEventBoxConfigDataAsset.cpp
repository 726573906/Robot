#include "RandomEventBoxConfigDataAsset.h"

bool URandomEventBoxConfigDataAsset::GetConfig(const FString& Id, FRandomEventBoxConfig& OutConfig) const
{
	if (!EventBoxConfigs || Id.IsEmpty()) return false;
	const FRandomEventBoxConfig* Row = EventBoxConfigs->FindRow<FRandomEventBoxConfig>(
		FName(*Id), TEXT("GetRandomEventBoxConfig"), false);
	return Row && Row->Id == Id && Row->IsValid() && (OutConfig = *Row, true);
}

bool URandomEventBoxConfigDataAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!EventBoxConfigs || EventBoxConfigs->GetRowNames().IsEmpty())
	{
		OutError = TEXT("随机事件盒子配置表为空。 ");
		return false;
	}
	TSet<FString> Ids;
	for (const FName RowName : EventBoxConfigs->GetRowNames())
	{
		const FRandomEventBoxConfig* Row = EventBoxConfigs->FindRow<FRandomEventBoxConfig>(
			RowName, TEXT("ValidateRandomEventBoxConfig"), false);
		FString Error;
		if (!Row || Row->Id != RowName.ToString() || Ids.Contains(Row->Id) || !Row->IsValid(&Error))
		{
			OutError = Error.IsEmpty() ? FString::Printf(TEXT("随机事件盒子配置行无效：%s。"), *RowName.ToString()) : Error;
			return false;
		}
		Ids.Add(Row->Id);
	}
	return true;
}
