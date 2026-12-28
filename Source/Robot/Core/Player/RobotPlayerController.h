
#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "ModularPlayerController.h"
#include "Robot/Core/Prompt/RobotPromptSubsystem.h"
#include "Robot/Modules/Buildings/Codex/CodexTypes.h"
#include "Robot/Modules/Buildings/Data/BuildingRepairData.h"
#include "Robot/Modules/Dialogue/RobotDialogueTypes.h"
#include "Robot/Modules/Planting/PlantingTypes.h"
#include "RobotPlayerController.generated.h"
class USaveGameComponent;
class UInventoryComponent;
struct FStreamableHandle;
class UConfigRegistryDataAsset;
class USaveGameManager;
class UBaseGameLayer;
class UBaseModuleInit;
class ARobotPlayerState;
class UWorldMembershipComponent;
class UWorldChatComponent;
class UBankNPCInteractionComponent;
class UTreasureChestComponent;
class UBaseStorageComponent;
class ARobotPlayerController;
class AGameMechanismPassword;

struct FTreasureChestRewardReadEntry
{
	int32 Slot = INDEX_NONE;
	int64 Count = 0;
	FString ItemId;
	float DurationSeconds = 0.0f;
};

struct FTreasureChestRewardReadSession
{
	int32 RequestId = INDEX_NONE;
	TWeakObjectPtr<ARobotPlayerController> OwnerController;
	TWeakObjectPtr<UTreasureChestComponent> TreasureChest;
	TWeakObjectPtr<UBaseStorageComponent> GarbagePileStorage;
	TWeakObjectPtr<ARobotPlayerState> Picker;
	bool bGarbagePileRewardRead = false;
	TArray<FTreasureChestRewardReadEntry> Entries;
	int32 CurrentIndex = INDEX_NONE;
	float CurrentDurationSeconds = 0.0f;
	float ElapsedSeconds = 0.0f;
	bool bAuthorizationPending = false;
	FString ContainerLockKey;
	FTimerHandle TimerHandle;
};

UENUM(BlueprintType)
enum class ERobotTreasureChestRewardReadState : uint8
{
	Started,
	ItemCompleted,
	Finished,
	Cancelled,
	Failed
};

UENUM(BlueprintType)
enum class ERobotContainerOperation : uint8
{
	Open,
	Take,
	Put,
	CancelRead
};

UENUM(BlueprintType)
enum class ERobotContainerRequestResult : uint8
{
	Accepted,
	ClientRejected,
	ServerRejected
};

UENUM(BlueprintType)
enum class ERobotCraftingOperation : uint8
{
	Start,
	Cancel,
	Take,
	Put
};

UENUM()
enum class ERobotMapStreamingOperation : uint8
{
	Load,
	Unload
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_SixParams(FOnRobotContainerRequestResult,
	int32, RequestId,
	ERobotContainerOperation, Operation,
	ERobotContainerRequestResult, Result,
	AActor*, ContainerActor,
	int32, Slot,
	int64, Count);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_SevenParams(FOnRobotTreasureChestRewardReadState,
	int32, RequestId,
	ERobotTreasureChestRewardReadState, State,
	AActor*, TreasureChestActor,
	int32, Slot,
	const FString&, ItemId,
	float, DurationSeconds,
	int32, RemainingCount);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_SevenParams(FOnRobotCraftingRequestResult,
	int32, RequestId,
	ERobotCraftingOperation, Operation,
	ERobotContainerRequestResult, Result,
	AActor*, BuildingActor,
	const FString&, RecipeId,
	int32, Slot,
	int64, Count);

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotCoreBlueprintResult,
	bool, bSucceeded, const FString&, BlueprintItemId,
	const TArray<FString>&, UnlockedBlueprintItemIds);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotCodexOperationResult,
	bool, bSucceeded, const FString&, ItemId, bool, bRemoved);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnRobotCodexPlayerPageResult, bool, bSucceeded, const FCodexPlayerPage&, Page);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotCodexEntryPageResult, const FCodexEntryPage&, Page);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotMiningOperationResult,
	bool, bSucceeded, FName, MineralType, int64, ItemCount);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotPlantingOperationResult,
	EPlantingOperationResult, Result, const FString&, ItemId, int64, ItemCount);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotBuildingRecycleResult,
	int32, RequestId, bool, bAccepted, AActor*, BuildingActor);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRobotDialogueRequestResult,
	int32, RequestId, EDialogueRequestResult, Result, const FDialogueNodeView&, Node);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnRobotDialogueEnded,
	FName, DialogueId, const TArray<FDialogueEndEvent>&, EndEvents);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnRobotRadarMapVisibilityChanged, bool, bOpen);

/**
 * 只有服务器和自己的数据放 Controller里
 */
UCLASS(Config = Game)
class ROBOT_API ARobotPlayerController : public AModularPlayerController
{
	GENERATED_BODY()
	ARobotPlayerController(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	void Server_LockHero();
	void Server_UnlockHero();
	/** 副本流送与小游戏分别持有共享角色锁，最后一个持有者释放时才恢复输入、移动和受伤状态。 */
	bool Server_AcquireHeroLock(bool bForMiniGame);
	void Server_ReleaseHeroLock(bool bForMiniGame);
	void TryCompletePendingMapLoad();
	void AbortPendingMapStreaming(FName ErrorCode, const FText& ErrorMessage);
	void ResetPendingMapStreaming();
	UPROPERTY(Transient)
	FTransform LastTransform = FTransform::Identity;
	UPROPERTY(Transient)
	FName CurrentMapId;
	/** 副本流送锁标记；小游戏通过独立引用计数持锁，互不释放对方状态。 */
	UPROPERTY(Transient)
	bool bHeroLockedForStreaming = false;
	UPROPERTY(Transient)
	int32 MiniGameHeroLockCount = 0;
	/** 共享角色锁的持有者数量，仅在归零时恢复角色状态。 */
	UPROPERTY(Transient)
	int32 ActiveHeroLockCount = 0;
	UPROPERTY(Transient)
	TWeakObjectPtr<AActor> StreamingLockedPawn;
	UPROPERTY(Transient)
	bool bStreamingPawnWasDamageable = true;
	UPROPERTY(Transient)
	int32 PendingMapOperationId = 0;
	UPROPERTY(Transient)
	int32 NextMapOperationId = 1;
	UPROPERTY(Transient)
	FName PendingMapId;
	UPROPERTY(Transient)
	ERobotMapStreamingOperation PendingMapOperation = ERobotMapStreamingOperation::Load;
	UPROPERTY(Transient)
	bool bPendingServerMapReady = false;
	UPROPERTY(Transient)
	bool bPendingClientMapReady = false;
	UPROPERTY(Transient)
	FVector PendingMapLocation = FVector::ZeroVector;
	UPROPERTY(Transient)
	FRotator PendingMapRotation = FRotator::ZeroRotator;

public:
	virtual void PostInitializeComponents() override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	/** 只返回本 Controller 对应的 PlayerState；复制尚未完成时可能为空。 */
	UFUNCTION(BlueprintPure, Category="Robot|Player")
	ARobotPlayerState* GetRobotPlayerState() const;
	/** 当前受控玩家是否处于可执行普通游戏操作的存活状态。 */
	UFUNCTION(BlueprintPure, Category="Robot|Death")
	bool CanPerformGameplayActions() const;
	/** 返回独立的世界成员列表与踢人通讯组件。 */
	UFUNCTION(BlueprintPure, Category="World|Players")
	UWorldMembershipComponent* GetWorldMembershipComponent() const { return WorldMembershipComponent; }
	/** 返回世界聊天通讯组件。 */
	UFUNCTION(BlueprintPure, Category="World|Chat")
	UWorldChatComponent* GetWorldChatComponent() const { return WorldChatComponent; }
	bool IsHeroLockedForStreaming() const { return bHeroLockedForStreaming; }
	/** 小游戏占用玩家时复用角色移动、受伤锁；仅服务器调用。 */
	bool Server_LockHeroForMiniGame();
	void Server_UnlockHeroForMiniGame();

	/** 服务器业务通过拥有者 RPC、本地业务直接转入客户端统一提示子系统。 */
	UFUNCTION(BlueprintCallable, Category="Robot|Prompt")
	void NotifyClientPrompt(FName Code, const FText& Message,
		ERobotPromptSeverity Severity = ERobotPromptSeverity::Error, int32 RequestId = -1);
	/** 存档异常后明确确认创建新档；只有新档异步写入成功并完成内存基线校验才允许进入世界。 */
	UFUNCTION(BlueprintCallable, Server, Reliable, Category="SaveGame|Recovery")
	void Req_ConfirmCreateNewSave();
	/** 存档异常后取消恢复；原存档不会被修改，本次进入结束。 */
	UFUNCTION(BlueprintCallable, Server, Reliable, Category="SaveGame|Recovery")
	void Req_CancelSaveRecovery();

	/** 向服务器提交四位机关密码；密码校验和开启状态都由服务器完成。 */
	UFUNCTION(BlueprintCallable, Category="Mechanism|Password")
	void Req_SubmitMechanismPassword(AActor* MechanismActor, const TArray<int32>& Digits);

	/** 正式客户端入口：先根据已复制状态预检查，再向服务器发送请求。 */
	UFUNCTION(BlueprintCallable, Category="Storage|Request")
	bool Req_OpenStorage(AActor* StorageActor);
	/** 在服务器校验并执行 Req_TakeStorageItem 请求。 */
	UFUNCTION(BlueprintCallable, Category="Storage|Request")
	bool Req_TakeStorageItem(AActor* StorageActor, int32 StorageSlot, int64 Count);
	/** 在服务器校验并执行 Req_PutStorageItem 请求。 */
	UFUNCTION(BlueprintCallable, Category="Storage|Request")
	bool Req_PutStorageItem(AActor* StorageActor, int32 InventorySlot, int32 StorageSlot, int64 Count);
	/** 在服务器校验并执行 Req_OpenTreasureChest 请求。 */
	UFUNCTION(BlueprintCallable, Category="TreasureChest|Request")
	bool Req_OpenTreasureChest(AActor* TreasureChestActor);
	/** 在服务器校验并执行 Req_TakeTreasureChestItem 请求。 */
	UFUNCTION(BlueprintCallable, Category="TreasureChest|Request")
	bool Req_TakeTreasureChestItem(AActor* TreasureChestActor, int32 ChestSlot, int64 Count);
	/** 在服务器校验并执行 Req_PutTreasureChestItem 请求。 */
	UFUNCTION(BlueprintCallable, Category="TreasureChest|Request")
	bool Req_PutTreasureChestItem(AActor* TreasureChestActor, int32 InventorySlot, int32 ChestSlot, int64 Count);
	/** 主动取消当前宝箱、副本容器或垃圾堆奖励读取；死亡也会自动取消且无需调用此接口。 */
	UFUNCTION(BlueprintCallable, Category="TreasureChest|Request")
	bool Req_CancelTreasureChestRewardRead();
	/** 建筑合成子功能请求；所有玩家按距离和服务器状态使用，不要求建筑所有权。 */
	UFUNCTION(BlueprintCallable, Category="Crafting|Request")
	bool Req_StartCrafting(AActor* BuildingActor, const FString& RecipeId);
	/** 在服务器校验并执行 Req_CancelCrafting 请求。 */
	UFUNCTION(BlueprintCallable, Category="Crafting|Request")
	bool Req_CancelCrafting(AActor* BuildingActor);
	/** 在服务器校验并执行 Req_TakeCraftingItem 请求。 */
	UFUNCTION(BlueprintCallable, Category="Crafting|Request")
	bool Req_TakeCraftingItem(AActor* BuildingActor, int32 CraftingSlot, int64 Count);
	/** 在服务器校验并执行 Req_PutCraftingItem 请求。 */
	UFUNCTION(BlueprintCallable, Category="Crafting|Request")
	bool Req_PutCraftingItem(AActor* BuildingActor, int32 InventorySlot, int32 CraftingSlot, int64 Count);
	/** 启动建筑回收机；仓库必须只含 1-10 个建筑道具且没有待领取产物。 */
	UFUNCTION(BlueprintCallable, Category="BuildingRecycler|Request")
	bool Req_StartBuildingRecycling(AActor* BuildingActor);
	/** 提交多个建筑维修道具，计时完成后统一恢复建筑血量。 */
	UFUNCTION(BlueprintCallable, Category="Building|Repair")
	bool Req_StartBuildingRepair(AActor* BuildingActor, const TArray<FBuildingRepairItemRequest>& Requests);
	/** 使用维修台中指定槽位的受损核心及对应材料启动计时维修。 */
	UFUNCTION(BlueprintCallable, Category="Repair|Request")
	bool Req_StartCoreRepair(AActor* BuildingActor, int32 CoreSlot);
	/** 通过核心维修台附近的交互入口安装背包机械核心。 */
	UFUNCTION(BlueprintCallable, Category="Repair|Request")
	bool Req_EquipMechanicalCore(AActor* BuildingActor, const FString& CoreItemId, int32 PreferredSlot = -1);
	/** 通过核心维修台附近的交互入口卸载机械核心。 */
	UFUNCTION(BlueprintCallable, Category="Repair|Request")
	bool Req_UnequipMechanicalCore(AActor* BuildingActor, int32 CoreSlot);
	/** 使用属性维修设施中已提交的材料启动当前玩家属性维修。 */
	UFUNCTION(BlueprintCallable, Category="Repair|Request")
	bool Req_StartPlayerAttributeRepair(AActor* BuildingActor, FGameplayTag Attribute, int64 MaterialCount);
	/** 在指定天赋建筑范围内发起节点升级。 */
	UFUNCTION(BlueprintCallable, Category="TalentTree|Request")
	bool Req_UpgradeTalent(AActor* BuildingActor, FGameplayTag Node);
	/** 在核心合成台消耗指定槽位图纸并写入玩家个人图纸存档。 */
	UFUNCTION(BlueprintCallable, Category="CoreCrafting|Request")
	bool Req_LearnCoreBlueprint(AActor* BuildingActor, int32 InventorySlot);
	/** 请求本人已学习的核心图纸列表。 */
	UFUNCTION(BlueprintCallable, Category="CoreCrafting|Request")
	bool Req_QueryCoreBlueprints(AActor* BuildingActor);
	/** 向本人图鉴提交背包指定槽位的一件道具。 */
	UFUNCTION(BlueprintCallable, Category="Codex|Request")
	bool Req_SubmitCodexItem(AActor* BuildingActor, int32 InventorySlot);
	/** 从本人图鉴移除指定道具并返还到目标背包槽。 */
	UFUNCTION(BlueprintCallable, Category="Codex|Request")
	bool Req_RemoveCodexItem(AActor* BuildingActor, const FString& ItemId, int32 InventorySlot);
	/** 分页查询当前世界已加载玩家的图鉴摘要。 */
	UFUNCTION(BlueprintCallable, Category="Codex|Request")
	bool Req_QueryCodexPlayers(AActor* BuildingActor, int32 PlayerOffset, int32 PlayerLimit);
	/** 分页查询指定世界玩家的图鉴道具实例。 */
	UFUNCTION(BlueprintCallable, Category="Codex|Request")
	bool Req_QueryCodexEntries(AActor* BuildingActor, const FString& TargetUserKey, int32 EntryOffset, int32 EntryLimit);
	/** 选择矿机后续生产的矿物类型。 */
	UFUNCTION(BlueprintCallable, Category="Mining|Request")
	bool Req_SelectMiningMineral(AActor* BuildingActor, FName MineralType);
	/** 领取矿机当前产物到目标背包槽。 */
	UFUNCTION(BlueprintCallable, Category="Mining|Request")
	bool Req_ClaimMiningOutput(AActor* BuildingActor, int32 InventorySlot);
	/** 将背包指定槽的一粒有效种子放入空种植器并开始生长。 */
	UFUNCTION(BlueprintCallable, Category="Planting|Request") bool Req_PlantSeed(AActor* BuildingActor, int32 InventorySlot);
	/** 消耗催熟道具；成熟后调用会返回 AlreadyMature 且不消耗。 */
	UFUNCTION(BlueprintCallable, Category="Planting|Request") bool Req_UsePlantAccelerator(AActor* BuildingActor, int32 InventorySlot);
	/** 成熟后收获到指定背包槽，并按当前季节结算变异。 */
	UFUNCTION(BlueprintCallable, Category="Planting|Request") bool Req_HarvestPlant(AActor* BuildingActor, int32 InventorySlot);
	/** 向杂交器 0/1 槽放入一粒种子。 */
	UFUNCTION(BlueprintCallable, Category="Planting|Request") bool Req_PutHybridSeed(AActor* BuildingActor, int32 InventorySlot, int32 HybridSlot);
	/** 杂交开始前取回 0/1 槽中的种子。 */
	UFUNCTION(BlueprintCallable, Category="Planting|Request") bool Req_TakeHybridSeed(AActor* BuildingActor, int32 HybridSlot, int32 InventorySlot);
	/** 手动开始杂交；相同种子会被拒绝，未配置组合固定等待 60 秒后失败。 */
	UFUNCTION(BlueprintCallable, Category="Planting|Request") bool Req_StartSeedHybrid(AActor* BuildingActor);
	/** 杂交计时结束后领取结果；失败结果会清空状态且不产生道具。 */
	UFUNCTION(BlueprintCallable, Category="Planting|Request") bool Req_CollectSeedHybrid(AActor* BuildingActor, int32 InventorySlot);
	/** 在 NPC 交互范围内打开当前玩家对应的商店购买窗口。 */
	UFUNCTION(BlueprintCallable, Category="Shop|Request")
	bool Req_OpenShop(AActor* ShopNPCActor);
	/** 在 NPC 交互范围内打开银行兑换窗口。 */
	UFUNCTION(BlueprintCallable, Category="Bank|Request")
	bool Req_OpenBank(AActor* BankNPCActor);
	/** 在资源点交互范围内申请一次服务器采集许可。 */
	UFUNCTION(BlueprintCallable, Category="Harvest|Request")
	bool Req_InteractHarvestResource(AActor* ResourceActor);
	/** 从带 DialogueInteractionComponent 的 NPC、道具或触发器开始分组对话。 */
	UFUNCTION(BlueprintCallable, Category="Dialogue|Request")
	bool Req_StartDialogue(AActor* DialogueActor);
	/** 无选项节点进入配置的 NextNodeId。 */
	UFUNCTION(BlueprintCallable, Category="Dialogue|Request")
	bool Req_AdvanceDialogue();
	/** 选择当前服务器节点中的可用选项。 */
	UFUNCTION(BlueprintCallable, Category="Dialogue|Request")
	bool Req_SelectDialogueOption(FName OptionId);
	/** 主动关闭当前会话，不会把对话标记为完成。 */
	UFUNCTION(BlueprintCallable, Category="Dialogue|Request")
	bool Req_EndDialogue();
	/** 当前客户端最后一次收到的有效节点快照；没有活动会话时返回空结构。 */
	UFUNCTION(BlueprintPure, Category="Dialogue|Request")
	FDialogueNodeView GetActiveDialogueNode() const { return ActiveDialogueNode; }

	/** OnContainerRequestResult 事件委托。 */
	UPROPERTY(BlueprintAssignable, Category="Container|Request")
	FOnRobotContainerRequestResult OnContainerRequestResult;
	/** 宝箱、副本容器和垃圾堆奖励逐件读取的开始、完成、结束与取消事件。 */
	UPROPERTY(BlueprintAssignable, Category="TreasureChest|Request")
	FOnRobotTreasureChestRewardReadState OnTreasureChestRewardReadState;
	/** OnCraftingRequestResult 事件委托。 */
	UPROPERTY(BlueprintAssignable, Category="Crafting|Request")
	FOnRobotCraftingRequestResult OnCraftingRequestResult;
	/** 核心图纸学习或查询完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="CoreCrafting|Request")
	FOnRobotCoreBlueprintResult OnCoreBlueprintResult;
	/** 图鉴提交或移除完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="Codex|Request")
	FOnRobotCodexOperationResult OnCodexOperationResult;
	/** 图鉴玩家摘要分页查询完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="Codex|Request")
	FOnRobotCodexPlayerPageResult OnCodexPlayerPageResult;
	/** 单个玩家图鉴条目分页查询完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="Codex|Request")
	FOnRobotCodexEntryPageResult OnCodexEntryPageResult;
	/** 矿机选择或领取完成事件。 */
	UPROPERTY(BlueprintAssignable, Category="Mining|Request")
	FOnRobotMiningOperationResult OnMiningOperationResult;
	UPROPERTY(BlueprintAssignable, Category="Planting|Request")
	FOnRobotPlantingOperationResult OnPlantingOperationResult;
	UPROPERTY(BlueprintAssignable, Category="BuildingRecycler")
	FOnRobotBuildingRecycleResult OnBuildingRecycleResult;
	/** 每次对话请求的最终结果和最新节点快照。 */
	UPROPERTY(BlueprintAssignable, Category="Dialogue|Request")
	FOnRobotDialogueRequestResult OnDialogueRequestResult;
	/** 进入结束节点后广播，结束事件已同时交给客户端 C++ 表现执行器。 */
	UPROPERTY(BlueprintAssignable, Category="Dialogue|Request")
	FOnRobotDialogueEnded OnDialogueEnded;
	/** 雷达核心状态变化接口；这里只转发打开/关闭请求，不实现具体地图界面。 */
	UPROPERTY(BlueprintAssignable, Category="Radar|Map")
	FOnRobotRadarMapVisibilityChanged OnRadarMapVisibilityChanged;
	/** 最近一次服务器下发的雷达地图状态；仅作为外部地图实现的查询接口。 */
	UPROPERTY(BlueprintReadOnly, Category="Radar|Map")
	bool bRadarMapOpenRequested = false;
	UFUNCTION(BlueprintPure, Category="Radar|Map")
	bool IsRadarMapOpenRequested() const { return bRadarMapOpenRequested; }

	/** 在服务器校验并执行 Req_LoadLevel 请求。 */
	UFUNCTION(BlueprintCallable, Server, Reliable, Category="Map|Request")
	void Req_LoadLevel(const FName& MapId);
	UFUNCTION(Client, Reliable)
	void Client_LoadLevelInstance(const FName& MapId, int32 OperationId);

	/** 在服务器校验并执行 Req_UnloadLevel 请求。 */
	UFUNCTION(BlueprintCallable, Server, Reliable, Category="Map|Request")
	void Req_UnloadLevel(const FName& MapId);
	UFUNCTION(Client, Reliable)
	void Client_UnloadLevelInstance(const FName& MapId, int32 OperationId);
	/** 雷达核心向拥有者发送地图打开/关闭请求；具体地图 UI 由外部绑定事件实现。 */
	UFUNCTION(Client, Reliable)
	void Client_RadarMapVisibilityChanged(bool bOpen);

	bool IsDungeon() const
	{
		return !CurrentMapId.IsNone();
	};
	bool IsInDungeon(const FName& MapId) const
	{
		return !MapId.IsNone() && CurrentMapId == MapId;
	}
	/** 已在副本内或正在加载该副本时，服务器都必须视为仍在使用该地图。 */
	bool IsUsingDungeonMap(const FName& MapId) const
	{
		return IsInDungeon(MapId)
			|| (!MapId.IsNone() && PendingMapOperationId != 0
				&& PendingMapOperation == ERobotMapStreamingOperation::Load && PendingMapId == MapId);
	}
	FName GetDungeonMapInUse() const
	{
		if (!CurrentMapId.IsNone()) return CurrentMapId;
		return PendingMapOperationId != 0 && PendingMapOperation == ERobotMapStreamingOperation::Load
			? PendingMapId : NAME_None;
	}
	bool Server_EnterWorldDungeon(FName MapId);
	void Server_LeaveWorldDungeon(FName MapId);


	void Server_Teleport(FVector Location, FRotator Rotation);

private:
	UFUNCTION(Client, Reliable)
	void Client_ReceivePrompt(FName Code, const FText& Message, ERobotPromptSeverity Severity, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Server_AcknowledgeMapStreaming(int32 OperationId, FName MapId,
		ERobotMapStreamingOperation Operation, bool bSucceeded);
	/** 独立的世界成员列表和踢人通讯组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="World|Players", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UWorldMembershipComponent> WorldMembershipComponent;
	/** 独立的世界聊天通讯组件。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="World|Chat", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UWorldChatComponent> WorldChatComponent;
	UFUNCTION(Server, Reliable)
	void Req_SubmitMechanismPasswordOnServer(AActor* MechanismActor, const TArray<int32>& Digits);

	UFUNCTION(Server, Reliable)
	void Req_OpenStorageOnServer(AActor* StorageActor, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_TakeStorageItemOnServer(AActor* StorageActor, int32 StorageSlot, int64 Count, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_PutStorageItemOnServer(AActor* StorageActor, int32 InventorySlot, int32 StorageSlot, int64 Count, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_OpenTreasureChestOnServer(AActor* TreasureChestActor, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_TakeTreasureChestItemOnServer(AActor* TreasureChestActor, int32 ChestSlot, int64 Count, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_PutTreasureChestItemOnServer(AActor* TreasureChestActor, int32 InventorySlot, int32 ChestSlot, int64 Count, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_CancelTreasureChestRewardReadOnServer(int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_StartCraftingOnServer(AActor* BuildingActor, const FString& RecipeId, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_CancelCraftingOnServer(AActor* BuildingActor, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_TakeCraftingItemOnServer(AActor* BuildingActor, int32 CraftingSlot, int64 Count, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_PutCraftingItemOnServer(AActor* BuildingActor, int32 InventorySlot, int32 CraftingSlot,
		int64 Count, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_StartBuildingRecyclingOnServer(AActor* BuildingActor, int32 RequestId);
	UFUNCTION(Client, Reliable)
	void Client_BuildingRecycleResult(int32 RequestId, bool bAccepted, AActor* BuildingActor);
	UFUNCTION(Server, Reliable)
	void Req_StartBuildingRepairOnServer(AActor* BuildingActor, const TArray<FBuildingRepairItemRequest>& Requests, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_StartCoreRepairOnServer(AActor* BuildingActor, int32 CoreSlot, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_EquipMechanicalCoreOnServer(AActor* BuildingActor, const FString& CoreItemId,
		int32 PreferredSlot, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_UnequipMechanicalCoreOnServer(AActor* BuildingActor, int32 CoreSlot, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_StartPlayerAttributeRepairOnServer(AActor* BuildingActor, FGameplayTag Attribute,
		int64 MaterialCount, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_UpgradeTalentOnServer(AActor* BuildingActor, FGameplayTag Node, int32 RequestId);
	/** 服务器权威校验并提交个人核心图纸学习事务。 */
	UFUNCTION(Server, Reliable)
	void Req_LearnCoreBlueprintOnServer(AActor* BuildingActor, int32 InventorySlot);
	/** 服务器返回当前认证玩家的核心图纸列表。 */
	UFUNCTION(Server, Reliable)
	void Req_QueryCoreBlueprintsOnServer(AActor* BuildingActor);
	/** 服务器从当前认证玩家背包提交图鉴道具。 */
	UFUNCTION(Server, Reliable)
	void Req_SubmitCodexItemOnServer(AActor* BuildingActor, int32 InventorySlot);
	/** 服务器从当前认证玩家图鉴移除道具。 */
	UFUNCTION(Server, Reliable)
	void Req_RemoveCodexItemOnServer(AActor* BuildingActor, const FString& ItemId, int32 InventorySlot);
	/** 服务器生成当前世界玩家图鉴只读快照。 */
	UFUNCTION(Server, Reliable)
	void Req_QueryCodexPlayersOnServer(AActor* BuildingActor, int32 PlayerOffset, int32 PlayerLimit);
	/** 服务器生成指定世界玩家的分页图鉴条目。 */
	UFUNCTION(Server, Reliable)
	void Req_QueryCodexEntriesOnServer(AActor* BuildingActor, const FString& TargetUserKey, int32 EntryOffset, int32 EntryLimit);
	/** 服务器切换矿机的目标矿物类型。 */
	UFUNCTION(Server, Reliable)
	void Req_SelectMiningMineralOnServer(AActor* BuildingActor, FName MineralType);
	/** 服务器领取矿机产物并提交耐久和背包事务。 */
	UFUNCTION(Server, Reliable)
	void Req_ClaimMiningOutputOnServer(AActor* BuildingActor, int32 InventorySlot);
	UFUNCTION(Server, Reliable) void Req_PlantSeedOnServer(AActor* BuildingActor, int32 InventorySlot);
	UFUNCTION(Server, Reliable) void Req_UsePlantAcceleratorOnServer(AActor* BuildingActor, int32 InventorySlot);
	UFUNCTION(Server, Reliable) void Req_HarvestPlantOnServer(AActor* BuildingActor, int32 InventorySlot);
	UFUNCTION(Server, Reliable) void Req_PutHybridSeedOnServer(AActor* BuildingActor, int32 InventorySlot, int32 HybridSlot);
	UFUNCTION(Server, Reliable) void Req_TakeHybridSeedOnServer(AActor* BuildingActor, int32 HybridSlot, int32 InventorySlot);
	UFUNCTION(Server, Reliable) void Req_StartSeedHybridOnServer(AActor* BuildingActor);
	UFUNCTION(Server, Reliable) void Req_CollectSeedHybridOnServer(AActor* BuildingActor, int32 InventorySlot);
	UFUNCTION(Server, Reliable)
	void Req_OpenShopOnServer(AActor* ShopNPCActor);
	UFUNCTION(Server, Reliable)
	void Req_OpenBankOnServer(AActor* BankNPCActor);
	UFUNCTION(Server, Reliable)
	void Req_InteractHarvestResourceOnServer(AActor* ResourceActor);
	UFUNCTION(Server, Reliable)
	void Req_StartDialogueOnServer(AActor* DialogueActor, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_AdvanceDialogueOnServer(int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_SelectDialogueOptionOnServer(FName OptionId, int32 RequestId);
	UFUNCTION(Server, Reliable)
	void Req_EndDialogueOnServer(int32 RequestId);
	UFUNCTION(Client, Reliable)
	void Client_DialogueRequestResult(int32 RequestId, EDialogueRequestResult Result,
		const FDialogueNodeView& Node, const TArray<FDialogueEndEvent>& EndEvents);
	UFUNCTION(Client, Reliable)
	void Client_ContainerRequestResult(int32 RequestId, ERobotContainerOperation Operation,
		ERobotContainerRequestResult Result, AActor* ContainerActor, int32 Slot, int64 Count);
	UFUNCTION(Client, Reliable)
	void Client_TreasureChestRewardReadState(int32 RequestId, ERobotTreasureChestRewardReadState State,
		AActor* TreasureChestActor, int32 Slot, const FString& ItemId,
		float DurationSeconds, int32 RemainingCount);
	UFUNCTION(Client, Reliable)
	void Client_CraftingRequestResult(int32 RequestId, ERobotCraftingOperation Operation,
		ERobotContainerRequestResult Result, AActor* BuildingActor, const FString& RecipeId, int32 Slot, int64 Count);
	/** 向客户端返回图纸学习或查询结果。 */
	UFUNCTION(Client, Reliable)
	void Client_CoreBlueprintResult(bool bSucceeded, const FString& BlueprintItemId,
		const TArray<FString>& UnlockedBlueprintItemIds);
	/** 向客户端返回图鉴提交或移除结果。 */
	UFUNCTION(Client, Reliable)
	void Client_CodexOperationResult(bool bSucceeded, const FString& ItemId, bool bRemoved);
	/** 向客户端返回世界玩家图鉴摘要页。 */
	UFUNCTION(Client, Reliable)
	void Client_CodexPlayerPageResult(bool bSucceeded, const FCodexPlayerPage& Page);
	/** 向客户端返回指定玩家的图鉴条目页。 */
	UFUNCTION(Client, Reliable)
	void Client_CodexEntryPageResult(const FCodexEntryPage& Page);
	/** 向客户端返回矿物选择或领取结果。 */
	UFUNCTION(Client, Reliable)
	void Client_MiningOperationResult(bool bSucceeded, FName MineralType, int64 ItemCount);
	UFUNCTION(Client, Reliable)
	void Client_PlantingOperationResult(EPlantingOperationResult Result, const FString& ItemId, int64 ItemCount);

	bool StartTreasureChestRewardRead(UTreasureChestComponent* TreasureChest, ARobotPlayerState* Picker, int32 RequestId);
	bool StartGarbagePileRewardRead(UBaseStorageComponent* Storage, ARobotPlayerState* Picker, int32 RequestId);
	bool HasActiveRewardRead() const;
	void CancelExistingRewardReads();
	void HandleTreasureChestRewardReadStep(int32 RequestId);
	void FinishTreasureChestRewardRead(int32 RequestId);
	void StopTreasureChestRewardRead(int32 RequestId, ERobotTreasureChestRewardReadState EndState,
		bool bBroadcastEndState, bool bUnlockChest);
	bool IsTreasureChestRewardReadOwnerDead(const FTreasureChestRewardReadSession& Session) const;
	void BroadcastTreasureChestRewardReadState(const FTreasureChestRewardReadSession& Session,
		ERobotTreasureChestRewardReadState State, int32 Slot, const FString& ItemId,
		float DurationSeconds, int32 RemainingCount);
	TMap<int32, FTreasureChestRewardReadSession> ActiveTreasureChestRewardReads;
	bool bRewardReadOpenPending = false;

	int32 NextContainerRequestId = 1;
	int32 AllocateContainerRequestId();
	void BroadcastClientRejected(int32 RequestId, ERobotContainerOperation Operation, AActor* ContainerActor,
		int32 Slot, int64 Count);
	int32 NextDialogueRequestId = 1;
	int32 AllocateDialogueRequestId();
	void BroadcastDialogueClientRejected(int32 RequestId, const FText& Message);
	void HandleDialogueAutoAdvance();
	FTimerHandle DialogueAutoAdvanceTimer;
	FName ActiveDialogueId;
	FName ActiveDialogueNodeId;
	UPROPERTY(Transient)
	FDialogueNodeView ActiveDialogueNode;
};
