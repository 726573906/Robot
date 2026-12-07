#pragma once

#include "CoreMinimal.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "CoreBlueprintSubsystem.generated.h"

class ARobotPlayerState;
class UCoreCraftingComponent;
class UCoreBlueprintSaveGame;

/** 核心图纸学习事务完成回调。 */
using FCoreBlueprintLearnCallback = TFunction<void(bool bSucceeded, const FString& BlueprintItemId)>;

/** 玩家个人核心图纸的加载、学习事务和权限查询服务。 */
UCLASS()
class ROBOT_API UCoreBlueprintSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	/** 注册核心图纸个人存档参与者。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** 解除服务器事件并清理运行时事务集合。 */
	virtual void Deinitialize() override;

	/** 判断玩家是否已经学习指定图纸道具。 */
	bool IsBlueprintUnlocked(const FUniqueNetIdRepl& UserId, const FString& BlueprintItemId) const;
	/** 返回玩家当前全部图纸道具 ID。 */
	void GetUnlockedBlueprints(const FUniqueNetIdRepl& UserId, TArray<FString>& OutBlueprintItemIds) const;
	/** 消耗指定背包槽的一张合法图纸并持久化个人权限。 */
	void Server_LearnBlueprint(ARobotPlayerState* PlayerState, UCoreCraftingComponent* Workbench, int32 InventorySlot, const FCoreBlueprintLearnCallback& Callback);

protected:
	/** 返回玩家个人核心图纸存档槽名称。 */
	virtual FString GetSlotName() const override;
	/** 返回核心图纸存档类型。 */
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;

private:
	/** 注册个人图纸存档参与者和玩家生命周期事件。 */
	void BindServer(FSubsystemCollectionBase& Collection);
	/** 在玩家背包就绪后开始恢复其全部未完成图纸事务。 */
	void RecoverPendingTransactions(const FUniqueNetIdRepl& UserId);
	/** 顺序恢复一笔图纸事务，完成后继续处理下一笔。 */
	void RecoverNextTransaction(const FUniqueNetIdRepl& UserId);
	/** 服务器开始加载玩家时读取个人图纸存档。 */
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	/** 玩家退出时提交个人图纸存档。 */
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	/** 所有玩家存档参与者就绪后恢复未完成的图纸事务。 */
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);

	/** 正在提交的玩家键，避免重复点击产生并发学习事务。 */
	TSet<FString> ActiveLearners;
};
