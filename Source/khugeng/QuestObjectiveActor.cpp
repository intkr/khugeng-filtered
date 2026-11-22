// Copyright Epic Games, Inc. All Rights Reserved.

#include "QuestObjectiveActor.h"

#include "Components/SceneComponent.h"
#include "Components/ArrowComponent.h"
#include "Components/SphereComponent.h"
#include "Kismet/GameplayStatics.h"

AQuestObjectiveActor::AQuestObjectiveActor()
{
	PrimaryActorTick.bCanEverTick = false;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	NavigationGoal = CreateDefaultSubobject<UArrowComponent>(TEXT("NavigationGoal"));
	NavigationGoal->SetupAttachment(SceneRoot);
	NavigationGoal->SetArrowColor(FLinearColor::Green);
	NavigationGoal->SetHiddenInGame(true);

	CompletionSphere = CreateDefaultSubobject<USphereComponent>(TEXT("CompletionSphere"));
	CompletionSphere->SetupAttachment(SceneRoot);
	CompletionSphere->InitSphereRadius(200.0f);
	CompletionSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CompletionSphere->SetCollisionResponseToAllChannels(ECR_Ignore);
	CompletionSphere->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	CompletionSphere->SetGenerateOverlapEvents(true);
}

void AQuestObjectiveActor::BeginPlay()
{
	Super::BeginPlay();

	CompletionSphere->OnComponentBeginOverlap.AddDynamic(this, &AQuestObjectiveActor::HandleCompletionSphereOverlap);
}

void AQuestObjectiveActor::SetObjectiveActive(bool bNewActive)
{
	bIsActive = bNewActive && !bIsCompleted;
	CompletionSphere->SetCollisionEnabled(bIsActive ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
}

void AQuestObjectiveActor::CompleteObjective()
{
	if (!bIsActive || bIsCompleted)
	{
		return;
	}

	bIsCompleted = true;
	SetObjectiveActive(false);
	OnObjectiveCompleted.Broadcast(this);
}

void AQuestObjectiveActor::ResetObjective()
{
	bIsCompleted = false;
	SetObjectiveActive(false);
}

void AQuestObjectiveActor::HandleCompletionSphereOverlap(
	UPrimitiveComponent* OverlappedComponent,
	AActor* OtherActor,
	UPrimitiveComponent* OtherComponent,
	int32 OtherBodyIndex,
	bool bFromSweep,
	const FHitResult& SweepResult)
{
	if (!bCompleteOnPlayerOverlap || !bIsActive || !OtherActor)
	{
		return;
	}

	if (OtherActor == UGameplayStatics::GetPlayerPawn(this, 0))
	{
		CompleteObjective();
	}
}

FVector AQuestObjectiveActor::GetNavigationGoalLocation() const
{
	return bUseNavigationGoal && NavigationGoal ? NavigationGoal->GetComponentLocation() : GetActorLocation();
}
