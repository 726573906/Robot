#pragma once

#include "CoreMinimal.h"
#include "Robot/Modules/Buildings/BaseBuilding.h"
#include "Robot/Modules/Interaction/BaseInteractiveComponent.h"
#include "Robot/Modules/Planting/PlantingTypes.h"
#include "PlantingBuilding.generated.h"

class ARobotPlayerState;

UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API UPlantingBuildingComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()
public:
	UPlantingBuildingComponent();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Planting|Security", meta=(ClampMin="50", ClampMax="1000")) float MaxAccessDistance = 300.0f;
	UFUNCTION(BlueprintPure, Category="Planting") bool Client_IsWithinAccessRange(const APawn* Pawn) const;
	bool Server_IsWithinAccessRange(const APawn* Pawn) const;
	UFUNCTION(BlueprintPure, Category="Planting") bool IsGrowing() const { return ReplicatedView.bGrowing; }
	UFUNCTION(BlueprintPure, Category="Planting") bool IsPlantingWorking() const { return ReplicatedView.bGrowing || !ReplicatedView.SeedItemId.IsEmpty(); }
	UFUNCTION(BlueprintPure, Category="Planting") FPlantingReplicatedView GetPlantingView() const { return ReplicatedView; }
	void Server_ApplyState(const FPlantingBuildingState& State);
private:
	FPlantingBuildingState ServerState;
	UPROPERTY(Replicated) FPlantingReplicatedView ReplicatedView;
};

UCLASS(Blueprintable)
class ROBOT_API APlantingBuilding : public ABaseBuilding
{
	GENERATED_BODY()
public:
	APlantingBuilding();
	virtual void SetData(const FBuildingConfig&, const FString&, const FString&, EBuildingState, int64, int64, float, float) override;
	virtual bool CanDismantleBuilding() const override;
	virtual void HandleServerDismantled() override;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly) TObjectPtr<USceneComponent> SceneRoot;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly) TObjectPtr<UPlantingBuildingComponent> PlantingComponent;
};

UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class ROBOT_API USeedHybridBuildingComponent : public UBaseInteractiveComponent
{
	GENERATED_BODY()
public:
	USeedHybridBuildingComponent();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category="Planting|Security", meta=(ClampMin="50", ClampMax="1000")) float MaxAccessDistance = 300.0f;
	UFUNCTION(BlueprintPure, Category="Planting") bool Client_IsWithinAccessRange(const APawn* Pawn) const;
	bool Server_IsWithinAccessRange(const APawn* Pawn) const;
	UFUNCTION(BlueprintPure, Category="Planting") FHybridReplicatedView GetHybridView() const { return ReplicatedView; }
	UFUNCTION(BlueprintPure, Category="Planting") bool IsHybridWorking() const { return ReplicatedView.bRunning || ReplicatedView.bFinished || !ReplicatedView.SeedItemIdA.IsEmpty() || !ReplicatedView.SeedItemIdB.IsEmpty(); }
	void Server_ApplyState(const FSeedHybridBuildingState& State);
private:
	FSeedHybridBuildingState ServerState;
	UPROPERTY(Replicated) FHybridReplicatedView ReplicatedView;
};

UCLASS(Blueprintable)
class ROBOT_API ASeedHybridBuilding : public ABaseBuilding
{
	GENERATED_BODY()
public:
	ASeedHybridBuilding();
	virtual void SetData(const FBuildingConfig&, const FString&, const FString&, EBuildingState, int64, int64, float, float) override;
	virtual bool CanDismantleBuilding() const override;
	virtual void HandleServerDismantled() override;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly) TObjectPtr<USceneComponent> SceneRoot;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly) TObjectPtr<USeedHybridBuildingComponent> HybridComponent;
};
