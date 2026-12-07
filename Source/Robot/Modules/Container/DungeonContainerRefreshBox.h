#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DungeonContainerRefreshBox.generated.h"

class UBoxComponent;

/** 玩家进入后标记指定副本在当前游戏日需要刷新；每个容器首次交互时完成自己的随机判定。 */
UCLASS(Blueprintable)
class ROBOT_API ADungeonContainerRefreshBox : public AActor
{
	GENERATED_BODY()

public:
	ADungeonContainerRefreshBox();

	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Dungeon Container")
	FString TriggerId;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Dungeon Container")
	TObjectPtr<UBoxComponent> RefreshBox;

protected:
	virtual void BeginPlay() override;

private:
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
};
