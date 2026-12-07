#pragma once

#include "CoreMinimal.h"
#include "AIController.h"
#include "AITypes.h"
#include "Perception/AIPerceptionTypes.h"
#include "MonsterAIController.generated.h"

class UAIPerceptionComponent;
struct FPathFollowingResult;
class UAISenseConfig_Damage;
class UAISenseConfig_Hearing;
class UAISenseConfig_Sight;
class UMonsterRuntimeComponent;
class UStateTreeAIComponent;

UCLASS()
class ROBOT_API AMonsterAIController : public AAIController
{
	GENERATED_BODY()

public:
	AMonsterAIController(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	virtual void OnPossess(APawn* InPawn) override;
	virtual void OnUnPossess() override;
	virtual void OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult& Result) override;

	UStateTreeAIComponent* GetStateTreeComponent() const { return StateTreeComponent; }
	UMonsterRuntimeComponent* GetMonsterRuntime() const;
	void StopMonsterLogic(const FString& Reason);

private:
	void ConfigureFromMonster();

	UFUNCTION()
	void HandleTargetPerceptionUpdated(AActor* Actor, FAIStimulus Stimulus);

	UPROPERTY(VisibleAnywhere, Category="Monster|AI")
	TObjectPtr<UAIPerceptionComponent> MonsterPerceptionComponent;

	UPROPERTY()
	TObjectPtr<UAISenseConfig_Sight> SightConfig;

	UPROPERTY()
	TObjectPtr<UAISenseConfig_Hearing> HearingConfig;

	UPROPERTY()
	TObjectPtr<UAISenseConfig_Damage> DamageConfig;

	UPROPERTY(VisibleAnywhere, Category="Monster|AI")
	TObjectPtr<UStateTreeAIComponent> StateTreeComponent;
};

