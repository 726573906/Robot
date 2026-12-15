
#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Items/Data/ItemDatas.h"
#include "UObject/Object.h"
#include "TreasureChestData.generated.h"

/**
 * 
 */
USTRUCT(BlueprintType)
struct FTreasureChestData : public FItemDatas
{
	GENERATED_BODY()

	UPROPERTY()
	FString UniqueId;

	UPROPERTY()
	bool bDepleted = false;
	UPROPERTY()
	bool bOpened = false;
	/** 奖励读条完成后获得领取资格的玩家身份键；取空前持续有效。 */
	UPROPERTY()
	FString RewardReadAuthorizedUserKey;
};
