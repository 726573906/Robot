#include "BackpackPetActor.h"

#include "PetStorageComponent.h"

ABackpackPetActor::ABackpackPetActor()
{
	PetStorage = CreateDefaultSubobject<UPetStorageComponent>(TEXT("PetStorage"));
}

void ABackpackPetActor::InitializePet(const FString& InPetId, const int32 InCoreSlotIndex,
	const FPetConfig& InConfig, ARobotPlayerState* InPlayerState)
{
	Super::InitializePet(InPetId, InCoreSlotIndex, InConfig, InPlayerState);
	if (HasAuthority() && PetStorage)
	{
		PetStorage->Server_InitPetStorage(InPlayerState, InCoreSlotIndex, InPetId);
	}
}
