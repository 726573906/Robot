// Fill out your copyright notice in the Description page of Project Settings.

#include "MechanicalCoreAttributeContainer.h"

UMechanicalCoreListAttributeContainer::UMechanicalCoreListAttributeContainer()
{
	SetKey(TEXT("202"));
}

bool UMechanicalCoreAttributeContainer::InitializeCoreAttribute(const FString& InCoreItemId,
	const FString& InKey, const TMap<FGameplayTag, float>& InAttributes)
{
	if (InCoreItemId.IsEmpty() || InKey.IsEmpty() || !SetKey(InKey)
		|| !InitCurrentAttribute(InAttributes))
	{
		return false;
	}
	CoreItemId = InCoreItemId;
	return true;
}
