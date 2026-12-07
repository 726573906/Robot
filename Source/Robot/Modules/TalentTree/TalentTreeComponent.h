
#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "GameplayTagContainer.h"
#include "Robot/Modules/TalentTree/TalentTreeTypes.h"
#include "TalentTreeComponent.generated.h"

class UTalentTreeSubsystem;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FOnTalentTreeRequestResult,
	int32, RequestId,
	FGameplayTag, Node,
	int32, Level,
	ETalentTreeRequestResult, Result);

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnTalentTreeChanged);

/** 玩家天赋树组件：服务器拥有权威状态，客户端只读复制状态并通过请求入口升级。 */
UCLASS(BlueprintType, Blueprintable, ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API URobotTalentTreeComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

	friend class UTalentTreeSubsystem;

public:
	URobotTalentTreeComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(ReplicatedUsing=OnRep_TalentTreeInitialized, BlueprintReadOnly, Category="TalentTree")
	bool bTalentTreeInitialized = false;

	UPROPERTY(ReplicatedUsing=OnRep_TalentPermissionPool, BlueprintReadOnly, Category="TalentTree")
	FRobotTalentPermissionPool ReplicatedPermissionPool;

	/** 初始化或天赋变更时一次性构建的功能数值快照。 */
	UPROPERTY(ReplicatedUsing=OnRep_TalentFunctionValues, BlueprintReadOnly, Category="TalentTree")
	TArray<FRobotTalentFunctionValue> ReplicatedFunctionValues;

	UFUNCTION()
	void OnRep_TalentPermissionPool();
	UFUNCTION()
	void OnRep_TalentTreeInitialized();
	UFUNCTION()
	void OnRep_TalentFunctionValues();

	/** 客户端是否已经收到可用的天赋权限池。 */
	UFUNCTION(BlueprintPure, Category="TalentTree")
	bool Client_IsInitialized() const { return bTalentTreeInitialized; }

	/** 获取客户端已复制或服务器权威的节点等级；未解锁返回 INDEX_NONE。 */
	UFUNCTION(BlueprintPure, Category="TalentTree")
	int32 GetTalentLevel(FGameplayTag Node) const;

	/** 指定节点是否已经存在于权限池中。 */
	UFUNCTION(BlueprintPure, Category="TalentTree")
	bool IsTalentNodeUnlocked(FGameplayTag Node) const;

	/** 是否真正持有指定节点权限；区别于节点已满足前置条件、可以升级。 */
	UFUNCTION(BlueprintPure, Category="TalentTree")
	bool HasTalentPermission(FGameplayTag Node, int32 MinimumLevel = 0) const;

	/** 读取天赋容器中的属性贡献，包括 XAttrKey 和 TalentTreeAttrKey。 */
	UFUNCTION(BlueprintPure, Category="TalentTree|Attributes")
	float GetTalentAttributeValue(FGameplayTag Attribute) const;

	/** 背包额外格子数；返回 InventorySlots 功能从 0 级到当前等级的累计值。 */
	UFUNCTION(BlueprintPure, Category="TalentTree|Inventory")
	int32 GetInventorySlotBonusFromTalentLevel() const;

	UFUNCTION(BlueprintPure, Category="TalentTree|Function")
	float GetTalentFunctionValue(FGameplayTag FunctionType) const;
	UFUNCTION(BlueprintPure, Category="TalentTree|Function")
	int32 GetMechanicalCoreSlotCount() const;
	UFUNCTION(BlueprintPure, Category="TalentTree|Function")
	int32 GetDataParsingLevel() const;
	UFUNCTION(BlueprintPure, Category="TalentTree|Function")
	float GetCarryCapacityBonus() const;
	UFUNCTION(BlueprintPure, Category="TalentTree|Function")
	float GetMoveSpeedBonus() const;

	/** 只使用已复制配置、权限池和背包做本地预检查。 */
	UFUNCTION(BlueprintPure, Category="TalentTree")
	bool Client_HasTalentUpgradeItems(FGameplayTag Node, int32 TargetLevel = -1) const;

	/** 综合初始化、解锁、配置和背包消耗判断节点当前能否升级。 */
	UFUNCTION(BlueprintPure, Category="TalentTree")
	bool Client_CanUpgradeTalentNode(FGameplayTag Node) const;
	bool Client_PrepareBuildingUpgrade(FGameplayTag Node, int32& OutRequestId);

	/** 权限池或初始化状态变化事件。 */
	UPROPERTY(BlueprintAssignable, Category="TalentTree")
	FOnTalentTreeChanged OnTalentTreeChanged;

	/** 单次升级请求的客户端完成/失败事件。 */
	UPROPERTY(BlueprintAssignable, Category="TalentTree|Request")
	FOnTalentTreeRequestResult OnTalentTreeRequestResult;

	bool Server_InitializeTalentTree(const FRobotTalentPermissionPool& InPool,
		const TMap<FGameplayTag, float>* SavedAttributes = nullptr);
	bool BuildTalentAttributes(TMap<FGameplayTag, float>& OutAttributes) const;
	bool BuildTalentRuntime(TMap<FGameplayTag, float>& OutAttributes,
		TArray<FRobotTalentFunctionValue>& OutFunctionValues) const;
	/** 从权限池重建天赋层属性，并按需保存玩家运行态。 */
	bool Server_RebuildAttributeBonuses(bool bPersistRuntimeData = true);

	UFUNCTION(Client, Reliable)
	void Client_TalentTreeRequestResult(int32 RequestId, FGameplayTag Node, int32 Level,
		ETalentTreeRequestResult Result);

private:
	void RebuildFunctionValueCache();
	TMap<FGameplayTag, float> FunctionValueCache;
	int32 NextTalentRequestId = 1;
	int32 AllocateTalentRequestId();
	void BroadcastClientRejected(int32 RequestId, FGameplayTag Node, int32 Level,
		ETalentTreeRequestResult Result);
};

