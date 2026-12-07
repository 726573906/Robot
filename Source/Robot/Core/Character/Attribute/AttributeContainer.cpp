// Fill out your copyright notice in the Description page of Project Settings.

#include "AttributeContainer.h"

#include "Tags/RobotAttributeTags.h"

const TMap<FGameplayTag, FinalAttrHandler>& UAttributeContainer::FinalAttrHandlers()
{
	static const TMap<FGameplayTag, FinalAttrHandler> Handlers =
	{
		{
			RobotAttributeTags::FinalAttrKey_Final_TotalATK,
			[](const TMap<FGameplayTag, float>& Attributes)
			{
				return UAttributeContainer::GetAttrValue(
					Attributes, RobotAttributeTags::XAttrKey_Base_PowerOutput);
			}
		}
	};
	return Handlers;
}

bool UAttributeContainer::IsDerivedAttribute(const FGameplayTag& Attribute)
{
	return FinalAttrHandlers().Contains(Attribute);
}

void UAttributeContainer::ValidateXAttribute()
{
	if (!XChanged)
	{
		return;
	}

	XAttribute.Reset();
	AddAttr(XAttribute, CurrentXAttribute);
	for (const TPair<FString, TObjectPtr<UAttributeContainer>>& Pair : Children)
	{
		if (IsValid(Pair.Value))
		{
			AddAttr(XAttribute, Pair.Value->GetAllXAttribute());
		}
	}
	XChanged = false;
}

void UAttributeContainer::Invalidate()
{
	XChanged = true;
	if (Parent)
	{
		Parent->Invalidate();
	}
	else
	{
		ValidateXAttribute();
	}
}

bool UAttributeContainer::SetKey(const FString& NewKey)
{
	if (Parent || NewKey.IsEmpty() || (!Key.IsEmpty() && Key != NewKey))
	{
		return false;
	}
	Key = NewKey;
	return true;
}

bool UAttributeContainer::InitCurrentAttribute(const TMap<FGameplayTag, float>& Attributes)
{
	TMap<FGameplayTag, float> ValidatedAttributes;
	for (const TPair<FGameplayTag, float>& Pair : Attributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
		if (IsDerivedAttribute(Pair.Key)) return false;
		ValidatedAttributes.Add(Pair.Key, Pair.Value);
	}
	CurrentXAttribute = MoveTemp(ValidatedAttributes);
	Invalidate();
	return true;
}

bool UAttributeContainer::SetCurrentAttribute(const FGameplayTag& Attribute, const float Value)
{
	if (!Attribute.IsValid() || IsDerivedAttribute(Attribute)
		|| !FMath::IsFinite(Value) || Value < 0.0f)
	{
		return false;
	}
	CurrentXAttribute.Add(Attribute, FMath::Max(0.0f, Value));
	Invalidate();
	return true;
}

float UAttributeContainer::GetCurrentXAttr(const FGameplayTag& Attribute) const
{
	return GetAttrValue(CurrentXAttribute, Attribute);
}

bool UAttributeContainer::ApplyReplicatedXAttribute(const TMap<FGameplayTag, float>& Attributes)
{
	TMap<FGameplayTag, float> ValidatedAttributes;
	for (const TPair<FGameplayTag, float>& Pair : Attributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f)
		{
			return false;
		}
		if (IsDerivedAttribute(Pair.Key)) return false;
		ValidatedAttributes.Add(Pair.Key, Pair.Value);
	}
	XAttribute = MoveTemp(ValidatedAttributes);
	XChanged = false;
	return true;
}

float UAttributeContainer::GetAttrValue(const TMap<FGameplayTag, float>& Attributes,
	const FGameplayTag& Key)
{
	const float* Value = Attributes.Find(Key);
	return Value && FMath::IsFinite(*Value) ? FMath::Max(0.0f, *Value) : 0.0f;
}

void UAttributeContainer::AddAttr(TMap<FGameplayTag, float>& AttributeWillAdd,
	const TMap<FGameplayTag, float>& ConfigAttribute)
{
	for (const TPair<FGameplayTag, float>& Pair : ConfigAttribute)
	{
		if (!Pair.Key.IsValid() || IsDerivedAttribute(Pair.Key)
			|| !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f) continue;
		float& CurrentValue = AttributeWillAdd.FindOrAdd(Pair.Key);
		CurrentValue = CurrentValue > MAX_flt - Pair.Value ? MAX_flt : CurrentValue + Pair.Value;
	}
}

const TMap<FGameplayTag, float>& UAttributeContainer::GetAllXAttribute()
{
	ValidateXAttribute();
	return XAttribute;
}

float UAttributeContainer::GetXAttr(const FGameplayTag& AttrKey)
{
	const TMap<FGameplayTag, float>& Attributes = GetAllXAttribute();
	if (const FinalAttrHandler* Handler = FinalAttrHandlers().Find(AttrKey))
	{
		const float Result = (*Handler)(Attributes);
		return FMath::IsFinite(Result) ? FMath::Max(0.0f, Result) : 0.0f;
	}
	return AttrKey.IsValid() ? GetAttrValue(Attributes, AttrKey) : 0.0f;
}

float UAttributeContainer::GetFinalDamage()
{
	return GetXAttr(RobotAttributeTags::FinalAttrKey_Final_TotalATK);
}

UAttributeContainer* UAttributeContainer::GetChild(const FString& ChildKey) const
{
	return Children.FindRef(ChildKey);
}

void UAttributeContainer::GetChildKeys(TArray<FString>& OutKeys) const
{
	OutKeys.Reset();
	Children.GetKeys(OutKeys);
}

bool UAttributeContainer::AddChild(UAttributeContainer* Child)
{
	if (!IsValid(Child) || Child == this || Child->GetKey().IsEmpty()
		|| Children.Contains(Child->GetKey()))
	{
		return false;
	}
	for (const UAttributeContainer* Ancestor = this; Ancestor; Ancestor = Ancestor->Parent)
	{
		if (Ancestor == Child) return false;
	}
	if (UAttributeContainer* OldParent = Child->Parent)
	{
		OldParent->RemoveChild(Child->GetKey());
	}
	Children.Add(Child->GetKey(), Child);
	Child->Parent = this;
	Invalidate();
	return true;
}

bool UAttributeContainer::RemoveChild(const FString& ChildKey)
{
	UAttributeContainer* Child = GetChild(ChildKey);
	if (!Child)
	{
		return false;
	}
	Child->Parent = nullptr;
	Children.Remove(ChildKey);
	Invalidate();
	return true;
}
