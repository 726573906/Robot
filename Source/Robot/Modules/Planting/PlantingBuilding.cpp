#include "PlantingBuilding.h"
#include "PlantingSubsystem.h"
#include "Components/SceneComponent.h"
#include "Net/UnrealNetwork.h"

namespace { ABaseBuilding* GetBuilding(const UActorComponent* C) { return C ? Cast<ABaseBuilding>(C->GetOwner()) : nullptr; } }
UPlantingBuildingComponent::UPlantingBuildingComponent() { PrimaryComponentTick.bCanEverTick = false; SetIsReplicatedByDefault(true); }
void UPlantingBuildingComponent::BeginPlay() { Super::BeginPlay(); if (GetOwner() && GetOwner()->HasAuthority()) if (UPlantingSubsystem* S = GetWorld()->GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) S->RegisterPlanter(this); }
void UPlantingBuildingComponent::EndPlay(const EEndPlayReason::Type R) { if (GetOwner() && GetOwner()->HasAuthority() && GetWorld() && GetWorld()->GetGameInstance()) if (UPlantingSubsystem* S = GetWorld()->GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) S->UnregisterPlanter(this); Super::EndPlay(R); }
void UPlantingBuildingComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const { Super::GetLifetimeReplicatedProps(OutLifetimeProps); DOREPLIFETIME(ThisClass, ReplicatedView); }
bool UPlantingBuildingComponent::Client_IsWithinAccessRange(const APawn* P) const { const ABaseBuilding* B = GetBuilding(this); return P && B && B->CanInteractWithBuilding() && FVector::DistSquared(P->GetActorLocation(), B->GetActorLocation()) <= FMath::Square(FMath::Max(50.f, MaxAccessDistance)); }
bool UPlantingBuildingComponent::Server_IsWithinAccessRange(const APawn* P) const { return GetOwner() && GetOwner()->HasAuthority() && Client_IsWithinAccessRange(P); }
void UPlantingBuildingComponent::Server_ApplyState(const FPlantingBuildingState& S) { if (GetOwner() && GetOwner()->HasAuthority()) { ServerState = S; ReplicatedView.PlantingId=S.PlantingId; ReplicatedView.SeedItemId=S.Seed.ItemId; ReplicatedView.bGrowing=S.bGrowing; ReplicatedView.ReadyUnixSeconds=S.ReadyUnixSeconds; GetOwner()->ForceNetUpdate(); } }
APlantingBuilding::APlantingBuilding() { SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot")); SetRootComponent(SceneRoot); PlantingComponent = CreateDefaultSubobject<UPlantingBuildingComponent>(TEXT("PlantingComponent")); }
void APlantingBuilding::SetData(const FBuildingConfig& C,const FString& I,const FString& P,EBuildingState S,int64 T,int64 D,float M,float H) { Super::SetData(C,I,P,S,T,D,M,H); if (HasAuthority() && PlantingComponent) if (UPlantingSubsystem* X=GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) X->RegisterPlanter(PlantingComponent); }
void APlantingBuilding::HandleServerDismantled() { if (HasAuthority()) if (UPlantingSubsystem* X=GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) X->Server_RemoveBuildingState(GetUniqueId()); }

USeedHybridBuildingComponent::USeedHybridBuildingComponent() { PrimaryComponentTick.bCanEverTick = false; SetIsReplicatedByDefault(true); }
void USeedHybridBuildingComponent::BeginPlay() { Super::BeginPlay(); if (GetOwner() && GetOwner()->HasAuthority()) if (UPlantingSubsystem* S=GetWorld()->GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) S->RegisterHybridizer(this); }
void USeedHybridBuildingComponent::EndPlay(const EEndPlayReason::Type R) { if (GetOwner() && GetOwner()->HasAuthority() && GetWorld() && GetWorld()->GetGameInstance()) if (UPlantingSubsystem* S=GetWorld()->GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) S->UnregisterHybridizer(this); Super::EndPlay(R); }
void USeedHybridBuildingComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const { Super::GetLifetimeReplicatedProps(OutLifetimeProps); DOREPLIFETIME(ThisClass, ReplicatedView); }
bool USeedHybridBuildingComponent::Client_IsWithinAccessRange(const APawn* P) const { const ABaseBuilding* B=GetBuilding(this); return P && B && B->CanInteractWithBuilding() && FVector::DistSquared(P->GetActorLocation(),B->GetActorLocation())<=FMath::Square(FMath::Max(50.f,MaxAccessDistance)); }
bool USeedHybridBuildingComponent::Server_IsWithinAccessRange(const APawn* P) const { return GetOwner() && GetOwner()->HasAuthority() && Client_IsWithinAccessRange(P); }
void USeedHybridBuildingComponent::Server_ApplyState(const FSeedHybridBuildingState& S) { if (GetOwner() && GetOwner()->HasAuthority()) { ServerState=S; ReplicatedView.SeedItemIdA=S.SeedA.ItemId; ReplicatedView.SeedItemIdB=S.SeedB.ItemId; ReplicatedView.bRunning=S.bRunning; ReplicatedView.bFinished=S.bFinished; ReplicatedView.bSuccess=S.bSuccess; ReplicatedView.ResultItemId=S.ResultItemId; ReplicatedView.ReadyUnixSeconds=S.ReadyUnixSeconds; GetOwner()->ForceNetUpdate(); } }
ASeedHybridBuilding::ASeedHybridBuilding() { SceneRoot=CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot")); SetRootComponent(SceneRoot); HybridComponent=CreateDefaultSubobject<USeedHybridBuildingComponent>(TEXT("HybridComponent")); }
void ASeedHybridBuilding::SetData(const FBuildingConfig& C,const FString& I,const FString& P,EBuildingState S,int64 T,int64 D,float M,float H) { Super::SetData(C,I,P,S,T,D,M,H); if (HasAuthority() && HybridComponent) if (UPlantingSubsystem* X=GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) X->RegisterHybridizer(HybridComponent); }
void ASeedHybridBuilding::HandleServerDismantled() { if (HasAuthority()) if (UPlantingSubsystem* X=GetGameInstance()->GetSubsystem<UPlantingSubsystem>()) X->Server_RemoveBuildingState(GetUniqueId()); }
