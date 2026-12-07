#pragma once

#include "CoreMinimal.h"
#include "CraftingRecipeConfig.h"
#include "Engine/DataAsset.h"
#include "Robot/Core/DataAsset/DataAssetName.h"
#include "CraftingConfigDataAsset.generated.h"

UCLASS()
class ROBOT_API UCraftingConfigDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 全部建筑合成配方表；行名必须与配方 Id 完全一致。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(RequiredAssetDataTags="RowStructure=/Script/Robot.CraftingRecipeConfig"))
	TObjectPtr<UDataTable> CraftingRecipeTable;

	/** 返回项目数据资产系统使用的合成配置主资产标识。 */
	virtual FPrimaryAssetId GetPrimaryAssetId() const override
	{
		return FPrimaryAssetId(UDataAssetName::GetRobotAssetType(), GetCraftingConfigDataAssetName());
	}

	/** 返回合成配置主资产固定名称。 */
	static FName GetCraftingConfigDataAssetName()
	{
		return TEXT("RobotCraftingConfigDataAsset");
	}

	/** 校验配方表结构、行名、分组、材料和产物的基础合法性。 */
	bool ValidateConfiguration(FString& OutError) const
	{
		OutError.Reset();
		if (!CraftingRecipeTable)
		{
			OutError = TEXT("CraftingRecipeTable 未配置。");
			return false;
		}
		const TArray<FName> RowNames = CraftingRecipeTable->GetRowNames();
		if (RowNames.IsEmpty())
		{
			OutError = TEXT("CraftingRecipeTable 没有任何配方行。");
			return false;
		}
		for (const FName RowName : RowNames)
		{
			const FCraftingRecipeConfig* Recipe = CraftingRecipeTable->FindRow<FCraftingRecipeConfig>(RowName, TEXT("ValidateCraftingConfiguration"), false);
			if (!Recipe || Recipe->Id.IsEmpty() || !Recipe->Id.Equals(RowName.ToString(), ESearchCase::CaseSensitive) || Recipe->Group.IsNone() || !Recipe->Result.IsValid() || Recipe->DurationSeconds < 0)
			{
				OutError = FString::Printf(TEXT("配方行无效：%s。"), *RowName.ToString());
				return false;
			}
			TSet<FString> MaterialKeys;
			for (const FCraftingRecipeItem& Material : Recipe->Materials)
			{
				const FString MaterialKey = FString::Printf(TEXT("%s|%d"), *Material.ItemId, Material.Value);
				if (!Material.IsValid() || MaterialKeys.Contains(MaterialKey))
				{
					OutError = FString::Printf(TEXT("配方 %s 包含无效或重复材料：%s。"), *Recipe->Id, *MaterialKey);
					return false;
				}
				MaterialKeys.Add(MaterialKey);
			}
		}
		return true;
	}

	/** 按配方 ID 和分组读取一条严格匹配的配方。 */
	bool GetRecipe(const FString& RecipeId, const FName Group, FCraftingRecipeConfig& OutRecipe) const
	{
		if (!CraftingRecipeTable || RecipeId.IsEmpty() || Group.IsNone())
		{
			return false;
		}
		const FCraftingRecipeConfig* Recipe = CraftingRecipeTable->FindRow<FCraftingRecipeConfig>(
			FName(*RecipeId), TEXT("GetCraftingRecipe"), false);
		if (!Recipe || !Recipe->Id.Equals(RecipeId, ESearchCase::CaseSensitive) || Recipe->Group != Group)
		{
			return false;
		}
		OutRecipe = *Recipe;
		return true;
	}

	/** 返回指定分组内行名与配方 ID 一致的全部配方。 */
	void GetRecipesForGroup(const FName Group, TArray<FCraftingRecipeConfig>& OutRecipes) const
	{
		OutRecipes.Reset();
		if (!CraftingRecipeTable || Group.IsNone())
		{
			return;
		}
		for (const FName RowName : CraftingRecipeTable->GetRowNames())
		{
			if (const FCraftingRecipeConfig* Recipe = CraftingRecipeTable->FindRow<FCraftingRecipeConfig>(
				RowName, TEXT("GetCraftingRecipesForGroup"), false))
			{
				if (Recipe->Group == Group && Recipe->Id.Equals(RowName.ToString(), ESearchCase::CaseSensitive))
				{
					OutRecipes.Add(*Recipe);
				}
			}
		}
	}
};
