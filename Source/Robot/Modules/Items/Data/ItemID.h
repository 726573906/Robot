
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "ItemID.generated.h"

/**
 * 
 */
UCLASS(Blueprintable)
class ROBOT_API UItemID : public UObject
{
	GENERATED_BODY()
	
	public:
	inline const static FString Money = "Money";

	/**
	 * 货币道具id
	 */
	UFUNCTION(BlueprintPure, Category="ItemId")
	static FString GetMoney()
	{
		return Money;
	}
};
