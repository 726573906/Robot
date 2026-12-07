// Fill out your copyright notice in the Description page of Project Settings.


#include "BaseInteractiveComponent.h"


// Sets default values for this component's properties
UBaseInteractiveComponent::UBaseInteractiveComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
}


// Called when the game starts
void UBaseInteractiveComponent::BeginPlay()
{
	Super::BeginPlay();

}


// Called every frame
void UBaseInteractiveComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

}

