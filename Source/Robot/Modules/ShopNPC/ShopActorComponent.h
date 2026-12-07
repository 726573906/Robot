
#pragma once

#include "CoreMinimal.h"
#include "Cfgs/NPCConfig.h"
#include "Data/ShopMessage.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "Robot/Core/SaveGame/SaveGameSubsystem.h"
#include "SaveGame/ShopSaveGame.h"
#include "ShopActorComponent.generated.h"

class UShopConfigDataAsset;
class UShopItem;

/** 单个商店库存的可复制键值条目；替代引擎不支持直接复制的 TMap。 */
USTRUCT()
struct FReplicatedShopInventoryEntry
{
	GENERATED_BODY()

	/** 商店配置键。 */
	UPROPERTY()
	FString Key;
	/** 当前剩余购买次数。 */
	UPROPERTY()
	int32 Count = 0;
};
struct FShopConfig;
class ARobotPlayerState;

UENUM(BlueprintType)
enum class EShopPurchaseResult : uint8
{
	Success,
	InvalidRequest,
	Unauthorized,
	SourceInvalid,
	TooFar,
	RateLimited,
	OutOfStock,
	InventoryRejected,
	SaveFailed,
	Busy
};

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UShopActorComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()
	friend class UShopSubsystem;

protected:
	virtual void BeginPlay() override;
	UPROPERTY(EditDefaultsOnly)
	FName NPCId;

	void InitShopItems(const TMap<FString, int32>& NewInventory, bool bRefreshDailyItems);

	bool GetShopConfigByKey(const FString& Key, FShopConfig& OutConfig);
	bool IsPurchaseRateLimited();

	UPROPERTY(EditDefaultsOnly, Category="Shop|Security", meta=(ClampMin="1", ClampMax="1000"))
	int32 MaxPurchasePerRequest = 100;

	UPROPERTY(EditDefaultsOnly, Category="Shop|Security", meta=(ClampMin="0.05", ClampMax="5.0"))
	float MinPurchaseInterval = 0.15f;

	double PurchaseAuthorizationExpiresAt = 0.0;
	double LastPurchaseRequestTime = -DBL_MAX;
	TWeakObjectPtr<AActor> AuthorizedShopActor;
	UPROPERTY(EditDefaultsOnly, Category="Shop|Security", meta=(ClampMin="50.0", ClampMax="5000.0"))
	float MaxShopDistance = 500.0f;

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	bool GetNPCConfig(FNPCConfig& NPCConfig);
	UShopConfigDataAsset* GetShopConfigDataAsset();
	/** 服务器权威及客户端重建后的库存索引；TMap 本身不参与网络复制。 */
	UPROPERTY(Transient, BlueprintReadOnly, Category="Shop")
	TMap<FString, int32> Inventory;
	/** 仅用于网络复制的库存条目数组。 */
	UPROPERTY(ReplicatedUsing=OnRep_Inventory)
	TArray<FReplicatedShopInventoryEntry> ReplicatedInventory;
	UPROPERTY(Transient, BlueprintReadOnly, Category="Shop")
	TArray<UShopItem*> ShopItems;
	UPROPERTY()
	bool bRefresh = true;

	/** 在服务器校验并执行 Req_Buy 请求。 */
	UFUNCTION(BlueprintCallable)
	void Req_Buy(FShopMessage Message);
	UFUNCTION(Client, Reliable)
	void Client_ShopAuthorized(AActor* ShopActor, float DurationSeconds);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnShopAuthorized, AActor*, ShopActor);
	/** 商店授权成功并可打开界面的事件。 */
	UPROPERTY(BlueprintAssignable, Category="Shop")
	FOnShopAuthorized OnShopAuthorized;
	bool MatchesNPCId(FName InNPCId) const { return NPCId == InNPCId; }

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Shop|Security")
	void Server_AuthorizeShopPurchaseFromSource(AActor* ShopActor, float DurationSeconds = 10.0f);

	UFUNCTION(Server, Reliable)
	void Req_BuyOnServer(FShopMessage Message);
	EShopPurchaseResult CheckBuy(const FShopMessage& Message, FShopConfig& OutConfig);

	UFUNCTION(Client, Reliable)
	void Client_BuyFinishedDetailed(FShopMessage Message, EShopPurchaseResult Result);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnShopPurchaseFinished, EShopPurchaseResult, Result);
	/** OnShopPurchaseFinished 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnShopPurchaseFinished OnShopPurchaseFinished;

private:
	/** 服务器把权威库存 Map 转换为稳定排序的复制数组。 */
	void RebuildReplicatedInventory();
	UFUNCTION()
	void OnRep_Inventory();
};

/** 玩家个人商店限购存档；不处理任何 UI。 */
UCLASS()
class ROBOT_API UShopSubsystem : public USaveGameSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	void InitializeShopComponent(UShopActorComponent* Component);
	void PurchaseTransactional(UShopActorComponent* Component, const FUniqueNetIdRepl& UserId,
		const FShopMessage& Message, const FShopConfig& Config, const FRobotWriteSaveCallback& Callback);

protected:
	virtual FString GetSlotName() const override;
	virtual TSubclassOf<UBaseSaveGame> GetSaveGameClass() override;
	virtual void Init(const FUniqueNetIdRepl& UserId) override;

private:
	static FString MakeInventoryKey(FName NPCId, const FString& ShopKey);
	static int32 GetUtcDayKey();
	ARobotPlayerState* FindPlayerState(const FUniqueNetIdRepl& UserId) const;
	void BindServer(FSubsystemCollectionBase& Collection);

	UFUNCTION()
	void OnServerStartGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerQuitGame(const FUniqueNetIdRepl& UserId);
	UFUNCTION()
	void OnServerPlayerReady(const FUniqueNetIdRepl& UserId, bool bLoadSucceeded);
	void TryCompletePendingLoads();
	void RecoverPendingPurchases(const FUniqueNetIdRepl& UserId, const FRobotWriteSaveCallback& Callback);
	void ProcessPurchase(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);
	void FinishPurchase(const FUniqueNetIdRepl& UserId, const FString& TransactionId,
		const FRobotWriteSaveCallback& Callback);

	TSet<FString> DailyRefreshUsers;
	TSet<FString> RefreshedDailyShopKeys;
	TSet<FString> ActivePurchaseTransactions;
	TMap<FString, FUniqueNetIdRepl> PendingLoadUsers;
	FTimerHandle PendingLoadTimer;
};
