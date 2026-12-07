#include "PlantingConfig.h"

bool UPlantingConfigDataAsset::GetPlantingById(const FString& Id, FPlantingConfig& Out) const
{
	if (Id.IsEmpty() || !PlantingConfigs) return false;
	const FPlantingConfig* Row = PlantingConfigs->FindRow<FPlantingConfig>(FName(*Id), TEXT("PlantingById"));
	if (!Row || Row->Id != Id || !Row->IsValid()) return false;
	Out = *Row; return true;
}
bool UPlantingConfigDataAsset::GetPlantingBySeed(const FString& SeedId, FPlantingConfig& Out) const
{
	if (!PlantingConfigs || SeedId.IsEmpty()) return false;
	for (const FName Name : PlantingConfigs->GetRowNames()) { if (const FPlantingConfig* Row = PlantingConfigs->FindRow<FPlantingConfig>(Name, TEXT("PlantingBySeed")); Row && Row->SeedItemId == SeedId && Row->IsValid()) { Out = *Row; return true; } }
	return false;
}
bool UPlantingConfigDataAsset::GetHybridBySeeds(const FString& A, const FString& B, FSeedHybridConfig& Out) const
{
	if (!HybridConfigs || A.IsEmpty() || B.IsEmpty() || A == B) return false;
	for (const FName Name : HybridConfigs->GetRowNames()) { if (const FSeedHybridConfig* Row = HybridConfigs->FindRow<FSeedHybridConfig>(Name, TEXT("HybridBySeeds")); Row && Row->IsValid() && ((Row->SeedItemId1 == A && Row->SeedItemId2 == B) || (Row->SeedItemId1 == B && Row->SeedItemId2 == A))) { Out = *Row; return true; } }
	return false;
}
bool UPlantingConfigDataAsset::ValidateConfiguration(FString& OutError) const
{
	OutError.Reset(); if (!PlantingConfigs || !HybridConfigs) { OutError = TEXT("PlantingConfigs 和 HybridConfigs 必须配置。"); return false; }
	for (const FName Name : PlantingConfigs->GetRowNames()) { FPlantingConfig C; if (!GetPlantingById(Name.ToString(), C)) { OutError = FString::Printf(TEXT("种植配置无效：%s"), *Name.ToString()); return false; } }
	for (const FName Name : HybridConfigs->GetRowNames()) { const FSeedHybridConfig* C = HybridConfigs->FindRow<FSeedHybridConfig>(Name, TEXT("ValidateHybrid")); if (!C || !C->IsValid()) { OutError = FString::Printf(TEXT("杂交配置无效：%s"), *Name.ToString()); return false; } }
	return true;
}
