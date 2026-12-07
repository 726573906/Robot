#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Robot/Modules/Chest/Data/TreasureChestData.h"
#include "Robot/Modules/Chest/TreasureChestComponent.h"
#include "Robot/Modules/Monster/MonsterTypes.h"
#include "MonsterCorpseActor.generated.h"

class UAnimInstance;
class USceneComponent;
class USkeletalMesh;
class USkeletalMeshComponent;

/**
 * 服务器重启时恢复的轻量怪物尸体。
 * 正常死亡时原 AMonsterCharacter 自身就是尸体；该 Actor 只用于在复活倒计时
 * 期间没有原怪物实例的存档恢复场景，并复用同一个奖励宝箱存档。
 */
UCLASS(Blueprintable)
class ROBOT_API AMonsterCorpseActor : public AActor
{
	GENERATED_BODY()

public:
	AMonsterCorpseActor();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void Server_InitializeCorpse(const FString& InRewardChestId,
		const FTreasureChestData& InitialRewardData,
		const FMonsterPresentationConfig& Presentation);

	UFUNCTION(BlueprintPure, Category="Monster|Reward")
	UTreasureChestComponent* GetRewardChest() const { return RewardChest; }

	UFUNCTION(BlueprintPure, Category="Monster|Reward")
	FString GetRewardChestId() const { return RewardChest ? RewardChest->GetTreasureChestId() : FString(); }

protected:
	UFUNCTION()
	void OnRep_Presentation();

	void ApplyPresentation();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Monster|Corpse")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Monster|Reward")
	TObjectPtr<UTreasureChestComponent> RewardChest;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Monster|Corpse")
	TObjectPtr<USkeletalMeshComponent> MeshComponent;

	UPROPERTY(ReplicatedUsing=OnRep_Presentation, BlueprintReadOnly, Category="Monster|Corpse")
	TObjectPtr<USkeletalMesh> PresentationMesh;

	UPROPERTY(ReplicatedUsing=OnRep_Presentation, BlueprintReadOnly, Category="Monster|Corpse")
	TSubclassOf<UAnimInstance> PresentationAnimClass;

	UPROPERTY(ReplicatedUsing=OnRep_Presentation, BlueprintReadOnly, Category="Monster|Corpse")
	float PresentationMeshScale = 1.0f;
};
