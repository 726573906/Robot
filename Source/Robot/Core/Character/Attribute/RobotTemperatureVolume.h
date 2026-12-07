#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RobotAttributeSystemTypes.h"
#include "RobotTemperatureVolume.generated.h"

class UBoxComponent;
class URobotAbilitySystemComponent;

/** 修改角色标准温度的环境盒；离开后角色按自身散热/回温逐步回到季节温度。 */
UCLASS(Blueprintable)
class ROBOT_API ARobotTemperatureVolume : public AActor
{
	GENERATED_BODY()

public:
	ARobotTemperatureVolume();
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	TObjectPtr<UBoxComponent> Box;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Temperature")
	FName SourceId = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Temperature", meta=(Categories="Robot.Temperature.Volume"))
	FGameplayTag Mode;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Temperature")
	int32 Priority = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Temperature")
	float FixedTemperature = 20.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Temperature")
	TArray<float> LevelTemperatures;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Temperature", meta=(ClampMin="0.0001"))
	float ExitReturnRatePerSecond = 0.2f;

protected:
	virtual void BeginPlay() override;
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* Overlapped, AActor* OtherActor,
		UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex, bool bFromSweep,
		const FHitResult& SweepResult);
	UFUNCTION()
	void HandleEndOverlap(UPrimitiveComponent* Overlapped, AActor* OtherActor,
		UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex);
	URobotAbilitySystemComponent* ResolveASC(AActor* Actor) const;
	TMap<TWeakObjectPtr<URobotAbilitySystemComponent>, int32> OverlappingAbilitySystems;
};

