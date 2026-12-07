#include "PetConfigDataAsset.h"

#include "Robot/Modules/Pet/PetActor.h"

bool UPetConfigDataAsset::GetPetConfig(const FString& PetId, FPetConfig& OutConfig) const
{
	if (PetId.IsEmpty() || !PetConfigs)
	{
		return false;
	}
	const FPetConfig* Config = PetConfigs->FindRow<FPetConfig>(FName(*PetId), TEXT("PetConfigDataAsset::GetPetConfig"));
	if (!Config || Config->Id != PetId || !Config->IsValid())
	{
		return false;
	}
	UClass* AppearanceClass = Config->AppearanceActorClass.TryLoadClass<APetActor>();
	if (!AppearanceClass || !AppearanceClass->IsChildOf(APetActor::StaticClass()))
	{
		return false;
	}
	OutConfig = *Config;
	return true;
}

bool UPetConfigDataAsset::GetEventConfig(const FName EventId, FPetEventConfig& OutConfig) const
{
	if (EventId.IsNone() || !PetEventConfigs)
	{
		return false;
	}
	const FPetEventConfig* Config = PetEventConfigs->FindRow<FPetEventConfig>(EventId, TEXT("PetConfigDataAsset::GetEventConfig"));
	if (!Config || Config->Id != EventId || !Config->IsValid())
	{
		return false;
	}
	OutConfig = *Config;
	return true;
}

bool UPetConfigDataAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset();
	if (!PetConfigs || PetConfigs->GetRowNames().IsEmpty())
	{
		OutError = TEXT("PetConfigs 未配置或没有宠物行。");
		return false;
	}
	for (const FName RowName : PetConfigs->GetRowNames())
	{
		FPetConfig Config;
		if (!GetPetConfig(RowName.ToString(), Config))
		{
			OutError = FString::Printf(TEXT("宠物配置无效：%s。"), *RowName.ToString());
			return false;
		}
	}
	if (!PetEventConfigs)
	{
		OutError = TEXT("PetEventConfigs 未配置。");
		return false;
	}
	for (const FName RowName : PetEventConfigs->GetRowNames())
	{
		FPetEventConfig Config;
		if (!GetEventConfig(RowName, Config))
		{
			OutError = FString::Printf(TEXT("宠物事件配置无效：%s。"), *RowName.ToString());
			return false;
		}
	}
	return true;
}
