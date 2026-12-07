#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RandomEventBox.generated.h"

class UBoxComponent;

/** 世界中放置的随机事件触发盒；冷却由服务器世界存档统一管理。 */
UCLASS(Blueprintable)
class ROBOT_API ARandomEventBox : public AActor
{
	GENERATED_BODY()

public:
	ARandomEventBox();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** 世界中该盒子实例的唯一 ID；所有玩家共享同一份冷却状态。 */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="RandomEventBox")
	FString BoxId;

	/** 指向随机事件盒子配置表中的配置行；为空时使用 BoxId。 */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="RandomEventBox")
	FString ConfigId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="RandomEventBox")
	TObjectPtr<UBoxComponent> TriggerBox;

	FString GetConfigId() const { return ConfigId.IsEmpty() ? BoxId : ConfigId; }

private:
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
};
