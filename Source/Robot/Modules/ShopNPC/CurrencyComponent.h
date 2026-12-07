#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "CurrencyComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnCurrencyChanged, int64, NewCurrency);

/** 玩家绑定的数值货币。仅向拥有者复制，不参与死亡掉落。 */
UCLASS(ClassGroup=(Shop), meta=(BlueprintSpawnableComponent))
class ROBOT_API UCurrencyComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	UCurrencyComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintPure, Category="Currency")
	int64 GetCurrency() const { return Currency; }

	UPROPERTY(BlueprintAssignable, Category="Currency")
	FOnCurrencyChanged OnCurrencyChanged;

	/** 仅服务器内部调用；数值下限为 0。 */
	void Server_SetCurrency(int64 NewCurrency);

private:
	UPROPERTY(ReplicatedUsing=OnRep_Currency, BlueprintReadOnly, Category="Currency", meta=(AllowPrivateAccess="true"))
	int64 Currency = 0;

	UFUNCTION()
	void OnRep_Currency();
};
