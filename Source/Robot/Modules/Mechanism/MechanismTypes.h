#pragma once

#include "CoreMinimal.h"
#include "MechanismTypes.generated.h"

class AGameMechanismBase;

UENUM(BlueprintType)
enum class EGameMechanismState : uint8
{
	Closed,
	Open
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnGameMechanismStateChanged,
	AGameMechanismBase*, Mechanism, EGameMechanismState, NewState);