#include "AttributeRepairBuilding.h"

#include "Components/SceneComponent.h"
#include "Robot/Modules/Crafting/CraftingSubsystem.h"

UPlayerAttributeRepairComponent::UPlayerAttributeRepairComponent()
{
	CraftingGroup = TEXT("PlayerAttributeRepair");
	CraftingInventorySize = 30;
}

bool UPlayerAttributeRepairComponent::ValidateConfiguration(FString& OutError) const
{
	if (!Super::ValidateConfiguration(OutError))
	{
		return false;
	}
	if (AttributeRepairRules.IsEmpty())
	{
		OutError = TEXT("AttributeRepairRules 至少需要配置一项玩家基础属性维修规则。");
		return false;
	}
	for (const TPair<FGameplayTag, FPlayerAttributeRepairRule>& Pair : AttributeRepairRules)
	{
		if (!Pair.Key.IsValid() || !Pair.Value.IsValid())
		{
			OutError = FString::Printf(TEXT("属性维修规则无效：Attribute=%s。"), *Pair.Key.ToString());
			return false;
		}
	}
	return true;
}

bool UPlayerAttributeRepairComponent::Server_StartPlayerAttributeRepair(ARobotPlayerState* PlayerState,
	const FGameplayTag Attribute, const int64 MaterialCount)
{
	UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Server_StartPlayerAttributeRepair(
		this, PlayerState, Attribute, MaterialCount);
}

bool UPlayerAttributeRepairComponent::Client_CanStartPlayerAttributeRepair(
	const ARobotPlayerState* PlayerState, const FGameplayTag Attribute, const int64 MaterialCount) const
{
	const UCraftingSubsystem* Subsystem = GetWorld() && GetWorld()->GetGameInstance()
		? GetWorld()->GetGameInstance()->GetSubsystem<UCraftingSubsystem>() : nullptr;
	return Subsystem && Subsystem->Client_CanStartPlayerAttributeRepair(
		this, PlayerState, Attribute, MaterialCount);
}

const FPlayerAttributeRepairRule* UPlayerAttributeRepairComponent::FindRepairRule(
	const FGameplayTag& Attribute) const
{
	return AttributeRepairRules.Find(Attribute);
}

APlayerAttributeRepairBuilding::APlayerAttributeRepairBuilding()
{
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	RepairComponent = CreateDefaultSubobject<UPlayerAttributeRepairComponent>(
		TEXT("PlayerAttributeRepairComponent"));
	RepairComponent->SetIsReplicated(true);
}
