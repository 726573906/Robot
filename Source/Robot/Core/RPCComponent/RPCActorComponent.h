
#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "RPCActorComponent.generated.h"

class ARobotPlayerController;
class UInventoryComponent;
class ARobotPlayerState;

UCLASS(BlueprintType, Abstract)
class ROBOT_API URPCActorComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	ARobotPlayerState* GetRobotPlayerState() const;
	UInventoryComponent* GetInventoryComponent() const;
	void Server_AddItemCommon(const int32 Slot, const FString& ItemId, int64 Count, const int32 NewValue);
	void Server_RemoveItemCommon(const int32 Slot, const FString& ItemId, int64 Count);
	bool Server_ExchangeItemsCommon(const FString& CostItemId, int64 CostCount,
		const FString& RewardItemId, int64 RewardCount, int32 RewardValue);
	bool Server_CheckSlotCommon(const FString& ItemId, const int64 ChangeCount, int64& OutChangeCount, int32& OutSlot, const int32 Slot = -1);
	int32 Server_GetTotalValueCommon(const FString& ItemId);

	UPROPERTY(ReplicatedUsing = OnRep_ServerCode)
	FText Server_Code;
	UFUNCTION()
	void OnRep_ServerCode();
	UFUNCTION()
	FUniqueNetIdRepl Client_GetPlatformUserId() const;
	FUniqueNetIdRepl Server_GetOwningPlatformUserId() const;
	FString Server_GetOwningPlayerAccountId() const;
};
