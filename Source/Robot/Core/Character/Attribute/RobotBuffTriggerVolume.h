#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "GameFramework/Actor.h"
#include "RobotBuffTriggerVolume.generated.h"

class UBoxComponent;
class URobotAbilitySystemComponent;

struct FRobotBuffOverlapState
{
	TWeakObjectPtr<URobotAbilitySystemComponent> ASC;
	bool bInside = true;
	int32 OverlapCount = 0;
	bool bApplied = false;
	float Elapsed = 0.0f;
	int32 Level = 0;
};

/** 进入延迟添加 Buff，离开延迟后逐级下降直至消失。 */
UCLASS(Blueprintable)
class ROBOT_API ARobotBuffTriggerVolume : public AActor
{
	GENERATED_BODY()

public:
	ARobotBuffTriggerVolume();
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	TObjectPtr<UBoxComponent> Box;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Buff")
	FName SourceId = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Buff", meta=(Categories="Robot.Buff"))
	FGameplayTag BuffId;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Buff", meta=(ClampMin="1"))
	int32 InitialLevel = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Buff", meta=(ClampMin="0.0"))
	float EnterDelaySeconds = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Buff", meta=(ClampMin="0.0"))
	float ExitDelaySeconds = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Buff", meta=(ClampMin="0.1"))
	float ExitLevelDownSeconds = 5.0f;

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
	TMap<TWeakObjectPtr<URobotAbilitySystemComponent>, FRobotBuffOverlapState> Overlaps;
};

