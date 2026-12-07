
#pragma once

#include "CoreMinimal.h"
#include "Components/GameFrameworkComponent.h"
#include "BaseInteractiveComponent.generated.h"


UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class ROBOT_API UBaseInteractiveComponent : public UGameFrameworkComponent
{
	GENERATED_BODY()

public:
	UBaseInteractiveComponent(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void BeginPlay() override;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interactive")
	FSoftObjectPath DefaultInteractIcon;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interactive")
	FSoftObjectPath DefaultRing;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interactive")
	FVector DefaultRingOffset;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interactive")
	FVector2D DefaultDrawSize = FVector2D(20.f, 20.f);
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interactive")
	float DefaultRange = 150.f;
	UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category = "Interactive")
	FText DefaultInfo;


public:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** 查询或计算 GetRange。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	float GetRange();

	float GetRange_Implementation()
	{
		return DefaultRange;
	}

	/** 查询或计算 GetInteractiveInfo。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	FText GetInteractiveInfo();

	FText GetInteractiveInfo_Implementation()
	{
		return DefaultInfo;
	}

	/** 执行 RingShowing。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	bool RingShowing();

	bool RingShowing_Implementation()
	{
		return false;
	}

	/** 查询或计算 GetRingOffset。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	FVector GetRingOffset();

	FVector GetRingOffset_Implementation()
	{
		return DefaultRingOffset;
	}

	/** 查询或计算 GetRingIcon。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	FSoftObjectPath GetRingIcon();

	FSoftObjectPath GetRingIcon_Implementation()
	{
		return DefaultRing;
	}

	/** 查询或计算 GetInteractIcon。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	FSoftObjectPath GetInteractIcon();

	FSoftObjectPath GetInteractIcon_Implementation()
	{
		return DefaultInteractIcon;
	}

	/** 查询或计算 GetDrawSize。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	FVector2D GetDrawSize();

	FVector2D GetDrawSize_Implementation()
	{
		return DefaultDrawSize;
	}

	/** 查询或计算 CheckInteractableState。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	bool CheckInteractableState();

	bool CheckInteractableState_Implementation()
	{
		return true;
	}

	/** 处理 OnStartHover 回调。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	void OnStartHover();

	void OnStartHover_Implementation()
	{
	}

	/** 处理 OnEndHover 回调。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	void OnEndHover();

	void OnEndHover_Implementation()
	{
	}

	/** 执行 ExecuteInteractive。 */
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "BaseInteractive")
	void ExecuteInteractive();

	void ExecuteInteractive_Implementation()
	{
	}


};
