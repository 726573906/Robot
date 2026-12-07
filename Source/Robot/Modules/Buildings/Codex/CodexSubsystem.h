#pragma once

#include "CoreMinimal.h"
#include "CodexTypes.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "CodexSubsystem.generated.h"

class ARobotPlayerState;
class UCodexBuildingComponent;
class UCodexSaveGame;
struct FCodexWorldPlayerData;
struct FItemData;

/** 图鉴提交或移除事务完成回调。 */
using FCodexOperationCallback = TFunction<void(bool bSucceeded, const FString& ItemId)>;

/** 世界图鉴的独立加载、玩家分区背包事务和全部存档玩家查询服务。 */
UCLASS()
class ROBOT_API UCodexSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	/** 注册当前世界图鉴存档参与者。 */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	/** 解除服务器事件并清理运行时事务集合。 */
	virtual void Deinitialize() override;

	/** 从玩家背包提交一件物品；每个 ItemId 只能提交一次。 */
	void Server_SubmitItem(ARobotPlayerState* PlayerState, UCodexBuildingComponent* Workbench, int32 InventorySlot, const FCodexOperationCallback& Callback);
	/** 从当前玩家的世界图鉴分区移除一件物品并返还背包。 */
	void Server_RemoveItem(ARobotPlayerState* PlayerState, UCodexBuildingComponent* Workbench, const FString& ItemId, int32 InventorySlot, const FCodexOperationCallback& Callback);
	/** 返回当前世界存档中全部玩家的轻量分页列表。 */
	bool GetWorldPlayerPage(int32 Offset, int32 Limit, FCodexPlayerPage& OutPage) const;
	/** 返回指定世界存档玩家的分页图鉴条目。 */
	bool GetPlayerEntryPage(const FString& TargetUserKey, int32 Offset, int32 Limit, FCodexEntryPage& OutPage) const;

protected:
	/** 返回当前世界图鉴存档使用的世界命名空间键。 */
	virtual FString GetSaveOwnerKey(const FUniqueNetIdRepl& UserId) const override;
	/** 图鉴始终使用当前世界作用域。 */
	virtual ERobotSaveScope GetSaveScope(const FUniqueNetIdRepl& UserId) const override;
	/** 返回当前世界图鉴存档槽名称。 */
	virtual FString GetSlotName() const override;
	/** 返回图鉴存档类型。 */
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;

private:
	/** 注册世界图鉴存档参与者和玩家生命周期事件。 */
	void BindServer(FSubsystemCollectionBase& Collection);
	/** 返回已经加载的当前世界图鉴存档。 */
	UCodexSaveGame* GetWorldCodexSave() const;
	/** 返回指定玩家的世界图鉴数据。 */
	FCodexWorldPlayerData* FindPlayerData(const FString& UserKey) const;
	/** 确保当前玩家在世界图鉴中有独立记录，并刷新显示名称。 */
	FCodexWorldPlayerData* EnsurePlayerData(const FUniqueNetIdRepl& UserId, bool& bOutChanged);
	/** 顺序登记当前等待玩家，并在记录持久化后完成对应加载屏障。 */
	void ProcessPendingLoads();
	/** 只向指定批次玩家报告本参与者加载结果。 */
	void CompleteLoadBatch(const TMap<FString, FUniqueNetIdRepl>& Players, bool bSucceeded) const;
	/** 建立单一的图鉴/背包跨存档事务。 */
	void BeginCodexTransaction(const FUniqueNetIdRepl& UserId, const FString& UserKey, const FItemData& Entry, int32 InventorySlot, bool bRemove, const TArray<FItemData>& OriginalItems, const FCodexOperationCallback& Callback);
	/** 在玩家背包就绪后开始恢复其全部未完成图鉴事务。 */
	void RecoverPendingTransactions(const FUniqueNetIdRepl& UserId);
	/** 顺序恢复一笔图鉴事务，完成后继续处理下一笔。 */
	void RecoverNextTransaction(const FUniqueNetIdRepl& UserId);
	/** 首名玩家进入时加载世界图鉴存档，后续玩家复用同一份数据。 */
	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	/** 玩家退出时提交当前世界图鉴存档。 */
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	/** 所有存档参与者就绪后恢复未完成的图鉴事务。 */
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);

	/** 正在执行提交/移除事务的玩家键。 */
	TSet<FString> ActiveUsers;
	/** 等待同一份世界图鉴存档加载完成的玩家。 */
	TMap<FString, FUniqueNetIdRepl> PendingLoadPlayers;
	/** 世界图鉴存档是否正在执行首次异步加载。 */
	bool bWorldLoadInProgress = false;
	/** 一批玩家世界图鉴记录是否正在执行异步保存。 */
	bool bPlayerRegistrationInProgress = false;
	/** 世界图鉴存档是否已经可用。 */
	bool bWorldSaveReady = false;
};
