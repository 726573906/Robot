#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/World/Data/RobotWorldInfo.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "WorldContextSubsystem.generated.h"

/** 只保存当前世界上下文，为各世界存档模块提供稳定且互相隔离的命名空间。 */
UCLASS()
class ROBOT_API UWorldContextSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	/** 设置当前正在创建或加入的世界；命名空间已冻结且目标不一致时返回 false。 */
	bool SetCurrentWorld(const FRobotWorldInfo& WorldInfo);
	/** 离开世界后清除上下文和冻结的存档命名空间。 */
	void ClearCurrentWorld();
	/** 返回当前完整世界注册信息。 */
	const FRobotWorldInfo& GetCurrentWorld() const { return CurrentWorld; }

	/** 返回当前世界独立存档命名空间；第一次成功解析后冻结。 */
	UFUNCTION(BlueprintPure, Category="World|Save")
	FString GetWorldSaveNamespace() const;

	/** Dedicated Server 启动时显式设置稳定世界 ID。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="World|Save")
	void Server_SetWorldSaveNamespace(const FString& InNamespace);

	/** 当前世界存档命名空间是否已经冻结。 */
	UFUNCTION(BlueprintPure, Category="World|Save")
	bool IsWorldSaveNamespaceLocked() const { return bWorldSaveNamespaceLocked; }

	/** 初始化 Dedicated Server 命令行提供的稳定世界 ID。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

private:
	/** 当前创建、开启或加入的完整世界信息。 */
	FRobotWorldInfo CurrentWorld;
	/** Dedicated Server 在命令行或服务器接口中设置的世界 ID。 */
	FString WorldSaveNamespaceOverride;
	/** 首次成功解析后冻结的文件系统安全世界存档目录名。 */
	mutable FString LockedWorldSaveNamespace;
	/** 防止运行期间切换到另一个世界而造成存档串档。 */
	mutable bool bWorldSaveNamespaceLocked = false;
	/** 保证 Dedicated Server 缺少世界 ID 的错误日志只输出一次。 */
	mutable bool bLoggedMissingDedicatedWorldSaveId = false;
};
