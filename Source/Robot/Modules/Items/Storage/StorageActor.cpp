// Fill out your copyright notice in the Description page of Project Settings.


#include "StorageActor.h"

#include "Components/SceneComponent.h"
#include "Robot/Modules/Items/BaseStorageComponent.h"
#include "Robot/Modules/PlayerState/PlayerStateSubsystem.h"


// Sets default values
AStorageActor::AStorageActor()
{
	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;
	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	// 1. Actor 启用复制
	bReplicates = true;
	// 2. 创建静态组件（自动复制，因为组件自身已设置 SetIsReplicatedByDefault(true)）
	StorageComponent = CreateDefaultSubobject<UBaseStorageComponent>(TEXT("StorageComponent"));
	StorageComponent->SetIsReplicated(true);
}

void AStorageActor::SetData(const FBuildingConfig& InBuildingConfig, const FString& InUniqueId,
	const FString& InParentUniqueId, const EBuildingState InState, const int64 InBuildStartTime,
	const int64 InBuildTime, const float InMaxHealth, const float InCurrentHealth)
{
	Super::SetData(InBuildingConfig, InUniqueId, InParentUniqueId, InState, InBuildStartTime,
		InBuildTime, InMaxHealth, InCurrentHealth);
	if (HasAuthority() && !InUniqueId.IsEmpty())
	{
		if (UPlayerStateSubsystem* StorageSubsystem = GetGameInstance()->GetSubsystem<UPlayerStateSubsystem>())
		{
			StorageSubsystem->Server_InitializeBuildingStorage(this);
		}
	}
}

// Called when the game starts or when spawned
void AStorageActor::BeginPlay()
{
	Super::BeginPlay();
	
}

// Called every frame
void AStorageActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
}

