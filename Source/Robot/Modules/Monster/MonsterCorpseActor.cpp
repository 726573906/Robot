#include "MonsterCorpseActor.h"

#include "Animation/AnimInstance.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Net/UnrealNetwork.h"
#include "Robot/Modules/Chest/TreasureChestComponent.h"

AMonsterCorpseActor::AMonsterCorpseActor()
{
	bReplicates = true;
	SetReplicateMovement(true);
	SetCanBeDamaged(false);
	PrimaryActorTick.bCanEverTick = false;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	MeshComponent = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("CorpseMesh"));
	MeshComponent->SetupAttachment(SceneRoot);
	MeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	RewardChest = CreateDefaultSubobject<UTreasureChestComponent>(TEXT("RewardChest"));
}

void AMonsterCorpseActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ThisClass, PresentationMesh);
	DOREPLIFETIME(ThisClass, PresentationAnimClass);
	DOREPLIFETIME(ThisClass, PresentationMeshScale);
}

void AMonsterCorpseActor::Server_InitializeCorpse(const FString& InRewardChestId,
	const FTreasureChestData& InitialRewardData, const FMonsterPresentationConfig& Presentation)
{
	if (!HasAuthority())
	{
		return;
	}
	PresentationMesh = Presentation.Mesh.IsNull() ? nullptr : Presentation.Mesh.LoadSynchronous();
	PresentationAnimClass = Presentation.AnimClass.IsNull() ? nullptr : Presentation.AnimClass.LoadSynchronous();
	PresentationMeshScale = FMath::Max(0.01f, Presentation.MeshScale);
	ApplyPresentation();
	if (RewardChest && !InRewardChestId.IsEmpty())
	{
		FTreasureChestData Data = InitialRewardData;
		Data.UniqueId = InRewardChestId;
		RewardChest->Server_SetAllowDeposits(false);
		RewardChest->Server_SetInitialData(Data);
	}
	ForceNetUpdate();
}

void AMonsterCorpseActor::OnRep_Presentation()
{
	ApplyPresentation();
}

void AMonsterCorpseActor::ApplyPresentation()
{
	if (!MeshComponent) return;
	if (PresentationMesh) MeshComponent->SetSkeletalMesh(PresentationMesh);
	if (PresentationAnimClass) MeshComponent->SetAnimInstanceClass(PresentationAnimClass);
	MeshComponent->SetRelativeScale3D(FVector(FMath::Max(0.01f, PresentationMeshScale)));
}
