#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DungeonContainerRefreshBox.generated.h"

class UBoxComponent;
class USceneComponent;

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
	/** 副本配置表中的地图 ID；为空时本 Actor 只处理容器日刷新。 */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Dungeon")
	FName DungeonMapId;
	/** 进入盒子时加载流送副本。与开放世界区域同时启用时，本选项优先。 */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Dungeon")
	bool bLoadDungeonOnOverlap = false;
	/** 将盒子范围视为开放世界副本区域，用于断线重连入口定位。 */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Dungeon")
	bool bTrackWorldDungeonArea = false;
	/** 玩家在副本内掉线或退出时，下次登录使用的入口位置。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Dungeon")
	TObjectPtr<USceneComponent> DungeonEntryPoint;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
	UFUNCTION()
	void HandleEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex);
};
