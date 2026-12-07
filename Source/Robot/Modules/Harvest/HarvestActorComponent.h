
#pragma once

#include "CoreMinimal.h"
#include "Data/HarvestMessage.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "HarvestActorComponent.generated.h"

UENUM(BlueprintType)
enum class EHarvestResult : uint8
{
	Success,
	InvalidRequest,
	Unauthorized,
	GrantExpired,
	SourceInvalid,
	TooFar,
	RateLimited,
	NotReady,
	InventoryFull,
	ResourceRejected,
	SaveFailed
};

struct FPendingHarvestGrant
{
	int32 RemainingCount = 0;
	double ExpiresAt = 0.0;
	double AvailableAt = 0.0;
	TWeakObjectPtr<AActor> SourceActor;
	FString ResourceInstanceId;
};

struct FClientHarvestGrant
{
	int32 RemainingCount = 0;
	double AvailableAt = 0.0;
	double ExpiresAt = 0.0;
	FString ItemId;
	int64 RewardCount = 0;
};

USTRUCT(BlueprintType)
struct FHarvestRewardConfig
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly)
	FString ItemId;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="1"))
	int64 Count = 1;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="1"))
	int32 MaxUsesPerResource = 1;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, meta=(ClampMin="0"))
	int64 RespawnSeconds = 300;
};

UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UHarvestActorComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

protected:
	UPROPERTY(EditDefaultsOnly, Category="Harvest|Security")
	TMap<FString, FHarvestRewardConfig> HarvestRewards;

	UPROPERTY(EditDefaultsOnly, Category="Harvest|Security", meta=(ClampMin="1"))
	int64 MaxRewardCount = 1000;

	UPROPERTY(EditDefaultsOnly, Category="Harvest|Security", meta=(ClampMin="0.05", ClampMax="10.0"))
	float MinHarvestInterval = 0.25f;
	UPROPERTY(EditDefaultsOnly, Category="Harvest|Security", meta=(ClampMin="0.1", ClampMax="30.0"))
	float HarvestGrantLifetime = 5.0f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Harvest|Timing", meta=(ClampMin="0", ClampMax="3600"))
	float HarvestDurationSeconds = 0.0f;
	UPROPERTY(EditDefaultsOnly, Category="Harvest|Security", meta=(ClampMin="50.0", ClampMax="5000.0"))
	float MaxHarvestDistance = 400.0f;

	TMap<FString, FPendingHarvestGrant> PendingHarvestGrants;
	TMap<FString, FClientHarvestGrant> ClientHarvestGrants;
	TMap<FString, double> LastHarvestTimes;
	static FString MakeGrantKey(const FString& Key, const FString& ResourceInstanceId);

public:
	/** 在服务器校验并执行 Req_Harvest 请求。 */
	UFUNCTION(BlueprintCallable, Category="Harvest|Request")
	bool Req_Harvest(FHarvestMessage Msg);

	UFUNCTION(Server, Reliable)
	void Req_HarvestOnServer(FHarvestMessage Msg);
	EHarvestResult CheckHarvest(const FHarvestMessage& Msg, FHarvestRewardConfig& OutReward);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Harvest|Security")
	bool Server_GrantHarvestFromSource(const FString& Key, AActor* SourceActor, const FString& ResourceInstanceId,
		int32 GrantCount = 1);
	UFUNCTION(Client, Reliable)
	void Client_HarvestGranted(FHarvestMessage Msg, int32 GrantCount, float DurationSeconds, float LifetimeSeconds);
	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="Harvest|WorldState")
	bool Server_CanConsumeResource(AActor* SourceActor, const FString& ResourceInstanceId, const FString& RewardKey);
	virtual bool Server_CanConsumeResource_Implementation(AActor* SourceActor, const FString& ResourceInstanceId,
		const FString& RewardKey);
	UFUNCTION(BlueprintNativeEvent, BlueprintAuthorityOnly, Category="Harvest|WorldState")
	void Server_OnResourceConsumed(AActor* SourceActor, const FString& ResourceInstanceId, const FString& RewardKey);
	virtual void Server_OnResourceConsumed_Implementation(AActor* SourceActor, const FString& ResourceInstanceId,
		const FString& RewardKey);

	UFUNCTION(Client, Reliable)
	void Client_HarvestFinishedDetailed(FHarvestMessage Msg, EHarvestResult Result);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnHarvestGranted, FHarvestMessage, Message);
	/** OnHarvestGranted 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnHarvestGranted OnHarvestGranted;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnHarvestFinishedDetailed, EHarvestResult, Result);
	/** OnHarvestFinishedDetailed 事件委托。 */
	UPROPERTY(BlueprintAssignable)
	FOnHarvestFinishedDetailed OnHarvestFinishedDetailed;
};
