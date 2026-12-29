#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameplayTagContainer.h"
#include "AttributeContainerFunctionLibrary.generated.h"

UCLASS()
class ROBOT_API UAttributeContainerFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category="Robot|Attribute")
	static float GetXAttr(UObject* TargetObject, const FGameplayTag& Attribute, bool& bSucceeded);
	UFUNCTION(BlueprintPure, Category="Robot|Attribute")
	static float GetCurrentXAttr(UObject* TargetObject, const FGameplayTag& Attribute, bool& bSucceeded);
	UFUNCTION(BlueprintCallable, Category="Robot|Attribute")
	static bool ServerAddCurrentXAttr(UObject* TargetObject, const FGameplayTag& Attribute, float Value);
	UFUNCTION(BlueprintPure, Category="Robot|Attribute")
	static bool CheckDie(UObject* TargetObject, bool& bSucceeded);
	UFUNCTION(BlueprintCallable, Category="Robot|Attribute")
	static bool StartDie(UObject* TargetObject);
	UFUNCTION(BlueprintCallable, Category="Robot|Attribute")
	static bool StartHitEffect(UObject* TargetObject);
};
