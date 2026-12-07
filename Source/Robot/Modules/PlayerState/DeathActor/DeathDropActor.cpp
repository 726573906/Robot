// Fill out your copyright notice in the Description page of Project Settings.


#include "DeathDropActor.h"

// Sets default values
ADeathDropActor::ADeathDropActor()
{
	// Set this actor to call Tick() every frame.  You can turn this off to improve performance if you don't need it.
	PrimaryActorTick.bCanEverTick = false;
	// 1. Actor 启用复制
	bReplicates = true;
}

// Called when the game starts or when spawned
void ADeathDropActor::BeginPlay()
{
	Super::BeginPlay();
}

// Called every frame
void ADeathDropActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
}
