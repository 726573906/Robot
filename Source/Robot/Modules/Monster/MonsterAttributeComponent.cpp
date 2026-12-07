#include "MonsterAttributeComponent.h"

#include "Net/UnrealNetwork.h"
#include "Robot/Core/Character/Attribute/AttributeContainer.h"
#include "Robot/Core/Character/Attribute/Tags/RobotAttributeTags.h"
#include "Robot/Core/Character/Attribute/Tags/RobotDamageTags.h"

UMonsterAttributeComponent::UMonsterAttributeComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UMonsterAttributeComponent::BeginPlay()
{
	Super::BeginPlay();
	if (!AttributeContainer)
	{
		AttributeContainer = NewObject<UAttributeContainer>(this, TEXT("MonsterAttributeContainer"));
		AttributeContainer->SetKey(TEXT("Monster"));
	}
}

void UMonsterAttributeComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, ReplicatedAttributes);
	DOREPLIFETIME(ThisClass, bDead);
}

bool UMonsterAttributeComponent::Server_InitializeAttributes(const TMap<FGameplayTag, float>& InAttributes,
	const TMap<FGameplayTag, float>& RestoredCurrentAttributes)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || InAttributes.IsEmpty()) return false;
	for (const TPair<FGameplayTag, float>& Pair : InAttributes)
	{
		if (!Pair.Key.IsValid() || UAttributeContainer::IsDerivedAttribute(Pair.Key)
			|| !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f) return false;
	}
	for (const TPair<FGameplayTag, float>& Pair : RestoredCurrentAttributes)
	{
		if (!Pair.Key.IsValid() || !FMath::IsFinite(Pair.Value) || Pair.Value < 0.0f
			|| !InAttributes.Contains(Pair.Key)) return false;
	}
	MaxAttributes = InAttributes;
	CurrentAttributes = InAttributes;
	for (const TPair<FGameplayTag, float>& Pair : RestoredCurrentAttributes)
	{
		CurrentAttributes.FindOrAdd(Pair.Key) = FMath::Clamp(Pair.Value, 0.0f, InAttributes.FindRef(Pair.Key));
	}
	bDead = false;
	RefreshDeadState();
	RebuildContainer();
	GetOwner()->ForceNetUpdate();
	return true;
}

float UMonsterAttributeComponent::ApplyToAttribute(const FGameplayTag Attribute, const float Damage)
{
	float* Current = CurrentAttributes.Find(Attribute);
	if (!Current || Damage <= 0.0f) return 0.0f;
	const float Applied = FMath::Min(FMath::Max(0.0f, *Current), Damage);
	*Current = FMath::Max(0.0f, *Current - Applied);
	return Applied;
}

bool UMonsterAttributeComponent::ResolveDamageAttributeOrder(const FGameplayTag DamageType,
	FGameplayTag& OutPrimary, FGameplayTag& OutSecondary)
{
	OutPrimary = FGameplayTag();
	OutSecondary = FGameplayTag();
	if (DamageType == RobotDamageTags::DamageType_Core)
	{
		OutPrimary = RobotAttributeTags::XAttrKey_Base_Insulation;
		OutSecondary = RobotAttributeTags::XAttrKey_Base_Core;
	}
	else if (DamageType == RobotDamageTags::DamageType_Structure)
	{
		OutPrimary = RobotAttributeTags::XAttrKey_Base_Armor;
		OutSecondary = RobotAttributeTags::XAttrKey_Base_Structure;
	}
	else if (DamageType == RobotDamageTags::DamageType_Energy)
	{
		OutPrimary = RobotAttributeTags::XAttrKey_Base_EnergyCapacity;
	}
	return OutPrimary.IsValid();
}

float UMonsterAttributeComponent::Server_ApplyDamage(const FGameplayTag DamageType, const float Damage,
	AActor* InstigatorActor)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || bDead || !FMath::IsFinite(Damage) || Damage <= 0.0f)
	{
		return 0.0f;
	}
	FGameplayTag Primary;
	FGameplayTag Secondary;
	if (!ResolveDamageAttributeOrder(DamageType, Primary, Secondary)) return 0.0f;
	float Remaining = Damage;
	float Applied = ApplyToAttribute(Primary, Remaining);
	Remaining -= Applied;
	if (Secondary.IsValid() && Remaining > UE_KINDA_SMALL_NUMBER)
	{
		const float SecondaryApplied = ApplyToAttribute(Secondary, Remaining);
		Applied += SecondaryApplied;
	}
	if (Applied <= UE_KINDA_SMALL_NUMBER) return 0.0f;
	RebuildContainer();
	OnDamageApplied.Broadcast(InstigatorActor, DamageType, Damage, Applied);
	RefreshDeadState();
	GetOwner()->ForceNetUpdate();
	return Applied;
}

float UMonsterAttributeComponent::GetCurrentAttribute(const FGameplayTag Attribute) const
{
	return CurrentAttributes.FindRef(Attribute);
}

float UMonsterAttributeComponent::GetMaxAttribute(const FGameplayTag Attribute) const
{
	return MaxAttributes.FindRef(Attribute);
}

float UMonsterAttributeComponent::GetAttackPower() const
{
	if (AttributeContainer)
	{
		const float Value = AttributeContainer->GetXAttr(RobotAttributeTags::FinalAttrKey_Final_TotalATK);
		if (FMath::IsFinite(Value) && Value > 0.0f) return Value;
	}
	return CurrentAttributes.FindRef(RobotAttributeTags::XAttrKey_Base_PowerOutput);
}

void UMonsterAttributeComponent::GetCurrentAttributeSnapshot(TMap<FGameplayTag, float>& OutAttributes) const
{
	OutAttributes = CurrentAttributes;
}

void UMonsterAttributeComponent::RefreshDeadState()
{
	if (bDead) return;
	const float Core = CurrentAttributes.FindRef(RobotAttributeTags::XAttrKey_Base_Core);
	const float Structure = CurrentAttributes.FindRef(RobotAttributeTags::XAttrKey_Base_Structure);
	const float Energy = CurrentAttributes.FindRef(RobotAttributeTags::XAttrKey_Base_EnergyCapacity);
	if (Core <= 0.0f || Structure <= 0.0f || Energy <= 0.0f)
	{
		bDead = true;
		OnDeath.Broadcast(GetOwner());
	}
}

void UMonsterAttributeComponent::RebuildContainer()
{
	if (!AttributeContainer)
	{
		AttributeContainer = NewObject<UAttributeContainer>(this, TEXT("MonsterAttributeContainer"));
		AttributeContainer->SetKey(TEXT("Monster"));
	}
	AttributeContainer->InitCurrentAttribute(CurrentAttributes);
	ReplicatedAttributes.Reset();
	TArray<FGameplayTag> Keys;
	CurrentAttributes.GetKeys(Keys);
	Keys.Sort([](const FGameplayTag& Left, const FGameplayTag& Right)
	{
		return Left.ToString() < Right.ToString();
	});
	for (const FGameplayTag& Key : Keys)
	{
		FMonsterReplicatedAttribute& Item = ReplicatedAttributes.AddDefaulted_GetRef();
		Item.Attribute = Key;
		Item.CurrentValue = CurrentAttributes.FindRef(Key);
		Item.MaxValue = MaxAttributes.FindRef(Key);
	}
	OnAttributesChanged.Broadcast();
}

void UMonsterAttributeComponent::OnRep_Attributes()
{
	CurrentAttributes.Reset();
	MaxAttributes.Reset();
	for (const FMonsterReplicatedAttribute& Item : ReplicatedAttributes)
	{
		if (Item.Attribute.IsValid() && FMath::IsFinite(Item.CurrentValue) && FMath::IsFinite(Item.MaxValue))
		{
			CurrentAttributes.Add(Item.Attribute, Item.CurrentValue);
			MaxAttributes.Add(Item.Attribute, Item.MaxValue);
		}
	}
	if (!AttributeContainer)
	{
		AttributeContainer = NewObject<UAttributeContainer>(this, TEXT("MonsterAttributeContainer"));
		AttributeContainer->SetKey(TEXT("Monster"));
	}
	AttributeContainer->InitCurrentAttribute(CurrentAttributes);
	OnAttributesChanged.Broadcast();
}

void UMonsterAttributeComponent::OnRep_Dead()
{
	if (bDead) OnDeath.Broadcast(GetOwner());
}
