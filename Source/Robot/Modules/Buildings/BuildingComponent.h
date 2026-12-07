
#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "BuildingComponent.generated.h"

UENUM(BlueprintType)
enum class ERobotRemoveBuildingFailureReason : uint8
{
	None,
	InvalidRequest,
	StorageNotEmpty,
	StorageBusy,
	CraftingNotEmpty,
	CraftingBusy,
	/** 建筑专属功能仍有待领取产物或未完成状态。 */
	FeatureBusy
};

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UBuildingComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	UBuildingComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** 玩家能够提交放置/拆除请求的最大距离。 */
	UPROPERTY(EditDefaultsOnly, Category="Building|Security", meta=(ClampMin="100.0", ClampMax="10000.0"))
	float MaxBuildDistance = 1000.0f;

	/** 同一玩家连续建筑请求之间的最短服务器间隔。 */
	UPROPERTY(EditDefaultsOnly, Category="Building|Security", meta=(ClampMin="0.05", ClampMax="5.0"))
	float MinBuildingRequestInterval = 0.15f;
	/** 客户端或服务器建筑事务等待完成的最长时间。 */
	UPROPERTY(EditDefaultsOnly, Category="Building|Reliability", meta=(ClampMin="5.0", ClampMax="300.0"))
	float BuildingRequestTimeoutSeconds = 30.0f;

	/** 服务器最近一次接收合法建筑请求的世界时间。 */
	double LastBuildingRequestTime = -DBL_MAX;
	/** 客户端当前是否存在尚未返回的建筑请求。 */
	bool bClientBuildingRequestPending = false;
	/** 服务器当前是否正在提交建筑跨存档事务。 */
	bool bServerBuildingTransactionPending = false;
	/** 客户端等待中的请求唯一 ID。 */
	FString ClientPendingRequestId;
	/** 服务器执行中的请求唯一 ID。 */
	FString ServerPendingRequestId;
	/** 客户端请求超时定时器。 */
	FTimerHandle ClientRequestTimeoutHandle;
	/** 服务器事务超时定时器。 */
	FTimerHandle ServerRequestTimeoutHandle;
	/** 检查并刷新服务器请求限流时间。 */
	bool IsRequestRateLimited();
	/** 检查客户端提交的建筑变换是否为有限、标准缩放的合法数据。 */
	bool IsTransformAllowed(const FTransform& Transform) const;
	/** 检查指定位置是否在当前玩家允许的建造距离内。 */
	bool IsLocationNearPlayer(const FVector& Location) const;
	/** 校验请求 ID 是否为规范 GUID。 */
	static bool IsRequestIdValid(const FString& RequestId);
	/** 启动客户端建筑请求超时保护。 */
	void StartClientRequestTimeout(const FString& RequestId, const FString& OperationId, bool bCreateRequest);
	/** 启动服务器建筑事务超时保护。 */
	void StartServerRequestTimeout(const FString& RequestId);
	/** 清除匹配请求的客户端等待状态。 */
	void ClearClientRequest(const FString& RequestId);
	/** 清除匹配请求的服务器执行状态。 */
	void ClearServerRequest(const FString& RequestId);

public:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	/**
	 * 客户端放置预检。检查配置父子关系、配置 Bounds、层级/子级数量以及 OccupiedBounds 重叠。
	 * 该结果只用于决定是否发送建造请求；最终数据变更始终由服务器执行并复制到客户端。
	 */
	UFUNCTION(BlueprintPure, Category="Building")
	bool Client_CanCreateBuilding(const FString& ItemId, const FTransform& Transform,
		const FString& ParentUniqueId) const;
	/** 客户端提交建筑放置请求；服务器会重新校验身份、配置和材料。 */
	UFUNCTION(BlueprintCallable)
	void Req_CreateBuilding(const FString& ItemId, const FTransform& Transform, FString ParentUniqueId);
	UFUNCTION(Server, Reliable)
	void Req_CreateBuildingOnServer(const FString& RequestId, const FString& ItemId, const FTransform& Transform,
		const FString& ParentUniqueId);
	/** 服务器验证放置请求并返回精确背包槽、数量和建筑道具实例值。 */
	bool Server_CheckCreateBuilding(const FString& ItemId, const FTransform& Transform,
		const FString& ParentUniqueId, int64& OutChangeCount, int32& OutSlot, int32& OutItemValue);
	UFUNCTION(Client, Reliable)
	void Client_CreateBuildingFinished(const FString& RequestId, const FString& ItemId, bool bSuccess);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnCreateBuildingFinished, const FString&, ItemId, bool, bSuccess);

	/** 建筑创建请求完成后通知客户端。 */
	UPROPERTY(BlueprintAssignable)
	FOnCreateBuildingFinished OnCreateBuildingFinished;

	/** 在服务器校验并执行 Req_RemoveBuilding 请求。 */
	UFUNCTION(BlueprintCallable)
	void Req_RemoveBuilding(const FString& UniqueId);
	UFUNCTION(Server, Reliable)
	void Req_RemoveBuildingOnServer(const FString& RequestId, const FString& UniqueId);
	/** 服务器验证拆除权限、功能占用、距离及背包接收空间。 */
	bool Server_CheckRemoveBuilding(const FString& UniqueId, int64& OutChangeCount,
		int32& OutSlot, ERobotRemoveBuildingFailureReason& OutFailureReason);
	UFUNCTION(Client, Reliable)
	void Client_RemoveBuildingFinished(const FString& RequestId, const FString& UniqueId, bool bSuccess,
		ERobotRemoveBuildingFailureReason FailureReason);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnRemoveBuildingFinished, const FString&, UniqueId, bool, bSuccess);

	/** OnRemoveBuildingFinished 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnRemoveBuildingFinished OnRemoveBuildingFinished;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnRemoveBuildingRejected, const FString&, UniqueId,
		ERobotRemoveBuildingFailureReason, FailureReason, const FText&, Message);
	/** 主动拆除失败事件；储物箱或合成子功能仍有物品/事务时会给出对应原因。 */
	UPROPERTY(BlueprintAssignable)
	FOnRemoveBuildingRejected OnRemoveBuildingRejected;
	/** 查询或计算 GetRemoveBuildingFailureMessage。 */
	UFUNCTION(BlueprintPure, Category="Building")
	static FText GetRemoveBuildingFailureMessage(ERobotRemoveBuildingFailureReason FailureReason);
};
