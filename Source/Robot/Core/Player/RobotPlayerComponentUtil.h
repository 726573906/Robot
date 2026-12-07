#pragma once

#include "CoreMinimal.h"
#include "GameFramework/OnlineReplStructs.h"

class ARobotPlayerState;
class UActorComponent;
class UInventoryComponent;

/**
 * 玩家组件共享的无状态上下文解析方法。
 *
 * 这里只负责从组件所有者解析 PlayerState、背包和认证身份，不承载业务 RPC，
 * 避免普通玩家组件为了使用这些通用能力而继承 URPCActorComponent。
 */
namespace RobotPlayerComponentUtil
{
	ROBOT_API bool CanPerformGameplayActions(const UActorComponent* Component);
	ROBOT_API ARobotPlayerState* GetRobotPlayerState(const UActorComponent* Component);
	ROBOT_API UInventoryComponent* GetInventoryComponent(const UActorComponent* Component);
	/** 客户端显示/本地云存档使用的平台身份；不能用于服务器授权。 */
	ROBOT_API FUniqueNetIdRepl GetClientUserId(const UActorComponent* Component);
	/** 服务器从拥有者 PlayerState 解析的平台身份。 */
	ROBOT_API FUniqueNetIdRepl GetServerUserId(const UActorComponent* Component,
		bool bRequirePlayerReady = true);
	ROBOT_API FString GetServerPlayerAccountId(const UActorComponent* Component,
		bool bRequirePlayerReady = true);

	ROBOT_API void ServerAddItem(const UActorComponent* Component, int32 Slot, const FString& ItemId,
		int64 Count, int32 NewValue);
	ROBOT_API void ServerRemoveItem(const UActorComponent* Component, int32 Slot, const FString& ItemId,
		int64 Count);
	ROBOT_API bool ServerExchangeItems(const UActorComponent* Component, const FString& CostItemId,
		int64 CostCount, const FString& RewardItemId, int64 RewardCount, int32 RewardValue);
	ROBOT_API bool ServerCheckSlot(const UActorComponent* Component, const FString& ItemId,
		int64 ChangeCount, int64& OutChangeCount, int32& OutSlot, int32 Slot = -1);
	ROBOT_API int32 ServerGetTotalValue(const UActorComponent* Component, const FString& ItemId);
}
