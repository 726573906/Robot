#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "NPCWorldStateComponent.generated.h"

UCLASS(ClassGroup=(NPC), meta=(BlueprintSpawnableComponent))
class ROBOT_API UNPCWorldStateComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()

public:
	UNPCWorldStateComponent();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="NPC|WorldState")
	bool Server_SetNPCActive(bool bNewActive);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="NPC|WorldState")
	bool Server_SaveNPCState();

	/** 查询 NPC 当前是否在世界中启用。 */
	UFUNCTION(BlueprintPure, Category="NPC|WorldState")
	bool IsNPCActive() const { return bActive; }

	const FString& GetNPCInstanceId() const { return NPCInstanceId; }
	void Server_ApplySavedState(const FTransform& Transform, bool bNewActive);

private:
	UPROPERTY(EditInstanceOnly, Category="NPC|WorldState")
	FString NPCInstanceId;

	UPROPERTY(ReplicatedUsing=OnRep_Active)
	bool bActive = true;

	UFUNCTION()
	void OnRep_Active();
	void ApplyActiveState();
};
