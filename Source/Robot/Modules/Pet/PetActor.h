#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "Robot/Modules/Pet/Cfgs/PetConfig.h"
#include "PetActor.generated.h"

class ARobotPlayerState;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnPetEventTriggered, FName, EventId, const FText&, Text, float, DisplayDurationSeconds);

/** 服务器权威的宠物跟随 Actor；外观由配置的 APetActor 子类提供。 */
UCLASS(Blueprintable)
class ROBOT_API APetActor : public ACharacter
{
	GENERATED_BODY()

public:
	APetActor();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent,
		class AController* EventInstigator, AActor* DamageCauser) override;

	virtual void InitializePet(const FString& InPetId, int32 InCoreSlotIndex,
		const FPetConfig& InConfig, ARobotPlayerState* InPlayerState);
	void Server_SetEvent(FName EventId, const FText& Text, float DisplayDurationSeconds);

	UFUNCTION(BlueprintPure, Category="Pet")
	FString GetPetId() const { return PetId; }
	UFUNCTION(BlueprintPure, Category="Pet")
	FString GetOwnerUserId() const { return OwnerUserId; }
	UFUNCTION(BlueprintPure, Category="Pet")
	FString GetOwnerPlayerAccountId() const { return OwnerPlayerAccountId; }
	UFUNCTION(BlueprintPure, Category="Pet")
	int32 GetCoreSlotIndex() const { return CoreSlotIndex; }
	UFUNCTION(BlueprintPure, Category="Pet")
	FName GetCurrentEventId() const { return CurrentEventId; }
	UFUNCTION(BlueprintPure, Category="Pet")
	FText GetCurrentEventText() const { return CurrentEventText; }
	const FPetConfig& GetFollowConfig() const { return PetConfig; }
	ARobotPlayerState* GetPetOwnerPlayerState() const { return PlayerState.Get(); }

	UPROPERTY(BlueprintAssignable, Category="Pet|Event")
	FOnPetEventTriggered OnPetEventTriggered;

protected:
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet")
	FString PetId;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet")
	FString OwnerUserId;
	/** 服务器生成的玩家身份；OwnerUserId 仅保留平台身份兼容。 */
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet|Identity")
	FString OwnerPlayerAccountId;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet")
	int32 CoreSlotIndex = INDEX_NONE;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet|Event")
	FName CurrentEventId;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet|Event")
	FText CurrentEventText;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet|Event")
	float CurrentEventDisplayDuration = 5.0f;
	UPROPERTY(Replicated, BlueprintReadOnly, Category="Pet|Event")
	int64 CurrentEventExpireUnixSeconds = 0;
	UPROPERTY(ReplicatedUsing=OnRep_CurrentEvent, BlueprintReadOnly, Category="Pet|Event")
	int32 EventSequence = 0;

	UFUNCTION()
	void OnRep_CurrentEvent();

private:
	FPetConfig PetConfig;
	TWeakObjectPtr<ARobotPlayerState> PlayerState;
};
