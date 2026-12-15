#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "Robot/Modules/World/Data/RobotWorldInfo.h"
#include "WorldRegistrySubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotWorldRegistryLoaded, bool, bSucceeded);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotWorldRegistrySaved, bool, bSucceeded);

/** 只负责服务世界列表的加载、查询和持久化，不负责在线会话。 */
UCLASS()
class ROBOT_API UWorldRegistrySubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	/** 读取服务世界注册表；并发请求合并。 */
	UFUNCTION(BlueprintCallable, Category="World Registry")
	void Req_LoadWorldRegistry();

	/** 返回当前已经读取的服务世界列表。 */
	UFUNCTION(BlueprintPure, Category="World Registry")
	TArray<FRobotWorldInfo> GetRegisteredWorlds() const { return RegisteredWorlds; }

	/** 服务世界注册表读取完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="World Registry")
	FOnRobotWorldRegistryLoaded OnWorldRegistryLoaded;

	/** 服务世界注册表保存完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="World Registry")
	FOnRobotWorldRegistrySaved OnWorldRegistrySaved;

	/** 注册表是否已经完成首次读取或空表初始化。 */
	bool IsLoaded() const { return bLoaded; }
	/** 新增或替换一个世界注册记录，并在写入失败时恢复内存旧值。 */
	void Server_UpsertWorld(const FRobotWorldInfo& WorldInfo,
		const FRobotWriteSaveCallback& Callback);
	/** 删除指定世界注册记录，并在写入失败时恢复内存旧值。 */
	void Server_RemoveWorld(const FString& WorldId,
		const FRobotWriteSaveCallback& Callback);

protected:
	/** 注册表使用固定服务所有者键，不归属于任意玩家或具体世界。 */
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	/** 注册表写入服务端世界范围目录。 */
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	/** 返回服务世界注册表专用存档槽。 */
	virtual FString GetSlotName() const override;
	/** 返回服务世界注册表存档类型。 */
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;

private:
	/** 处理注册表异步读取，并在没有存档时初始化空注册表。 */
	void FinishLoad(bool bSucceeded, bool bSaveNotFound, UBaseSaveGame* SaveGame);
	/** 当前内存中的权威服务世界注册列表。 */
	TArray<FRobotWorldInfo> RegisteredWorlds;
	/** 是否已经获得可用注册表，包含首次初始化出的空表。 */
	bool bLoaded = false;
	/** 防止多个界面请求并发读取同一注册表。 */
	bool bLoadInProgress = false;
};
