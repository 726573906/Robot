
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "PostAreaItemRequest.generated.h"

USTRUCT()
struct FPostAreaItemRequest
{
	GENERATED_BODY()
	
	FGuid Guid;

	TWeakObjectPtr<AActor> Actor;

	FPostAreaItemRequest() = default;
	FPostAreaItemRequest(FGuid InGuid, TWeakObjectPtr<AActor> InActor): Guid(InGuid), Actor(InActor) {}
};
