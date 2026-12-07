#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PetEventBox.generated.h"

class UBoxComponent;

/** 宠物进入后触发 EventId 的服务器权威事件盒子。 */
UCLASS(Blueprintable)
class ROBOT_API APetEventBox : public AActor
{
	GENERATED_BODY()

public:
	APetEventBox();
	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(EditInstanceOnly, Replicated, BlueprintReadOnly, Category="Pet|Event")
	FName EventId;

	/** 服务器运行时切换事件 ID；已在盒子内的宠物会立即尝试触发新文本。 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category="Pet|Event")
	void SetEventId(FName NewEventId);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pet|Event")
	TObjectPtr<UBoxComponent> EventBox;

private:
	UFUNCTION()
	void HandleBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
	void TriggerForPet(class APetActor* Pet) const;
};
