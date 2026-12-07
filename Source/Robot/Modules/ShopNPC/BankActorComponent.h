#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "BankActorComponent.generated.h"

class UBankNPCInteractionComponent;

UENUM(BlueprintType)
enum class EBankExchangeResult : uint8
{
	Success,
	InvalidRequest,
	Unauthorized,
	TooFar,
	InsufficientFunds,
	InventoryRejected,
	SaveFailed
};

/** 玩家侧银行组件：在授权的银行 NPC 处进行数值货币/货币道具互换。 */
UCLASS(ClassGroup=(Shop), meta=(BlueprintSpawnableComponent))
class ROBOT_API UBankActorComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UBankActorComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	UFUNCTION(BlueprintCallable, Category="Bank")
	void Req_DepositMoneyItems(int64 Count = 1);
	UFUNCTION(BlueprintCallable, Category="Bank")
	void Req_WithdrawMoneyItems(int64 Count = 1);

	UFUNCTION(Client, Reliable)
	void Client_BankAuthorized(AActor* BankActor, float DurationSeconds);
	UFUNCTION(Client, Reliable)
	void Client_BankExchangeFinished(EBankExchangeResult Result);
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBankAuthorized, AActor*, BankActor);
	UPROPERTY(BlueprintAssignable, Category="Bank")
	FOnBankAuthorized OnBankAuthorized;
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Bank|Security")
	void Server_AuthorizeBankFromSource(AActor* BankActor, float DurationSeconds = 10.0f);

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBankExchangeFinished, EBankExchangeResult, Result);
	UPROPERTY(BlueprintAssignable, Category="Bank")
	FOnBankExchangeFinished OnBankExchangeFinished;

protected:
	virtual void BeginPlay() override;

private:
	UPROPERTY(EditDefaultsOnly, Category="Bank|Security", meta=(ClampMin="50.0", ClampMax="5000.0"))
	float MaxBankDistance = 500.0f;
	UPROPERTY(EditDefaultsOnly, Category="Bank|Security", meta=(ClampMin="0.1", ClampMax="60.0"))
	float AuthorizationSeconds = 10.0f;

	double AuthorizationExpiresAt = 0.0;
	TWeakObjectPtr<AActor> AuthorizedBankActor;

	void Req_Exchange(bool bDeposit, int64 Count);
	UFUNCTION(Server, Reliable)
	void Req_ExchangeOnServer(bool bDeposit, int64 Count);
	void ExecuteExchange(bool bDeposit, int64 Count);
	void FinishExchange(EBankExchangeResult Result);
};
