#include "AmbientNPCController.h"
#include "AmbientNPCCharacter.h"
#include "Navigation/CrowdFollowingComponent.h"

AAmbientNPCController::AAmbientNPCController(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UCrowdFollowingComponent>(TEXT("PathFollowingComponent")))
{
	if (UCrowdFollowingComponent* Crowd = Cast<UCrowdFollowingComponent>(GetPathFollowingComponent()))
	{
		Crowd->SetCrowdSeparation(true, false);
		Crowd->SetCrowdSeparationWeight(2.f, false);
		Crowd->SetCrowdAvoidanceQuality(ECrowdAvoidanceQuality::Medium, false);
		Crowd->SetCrowdCollisionQueryRange(600.f, false);
	}
}

void AAmbientNPCController::OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult& Result)
{
	Super::OnMoveCompleted(RequestID, Result);
	if (AAmbientNPCCharacter* Person = Cast<AAmbientNPCCharacter>(GetPawn()))
		Person->HandleMoveCompleted(RequestID, Result.IsSuccess());
}

void AAmbientNPCController::SetSimulationPaused(bool bPaused)
{
	if (UCrowdFollowingComponent* Crowd = Cast<UCrowdFollowingComponent>(GetPathFollowingComponent()))
	{
		Crowd->SetCrowdSimulationState(bPaused ? ECrowdSimulationState::Disabled : ECrowdSimulationState::Enabled);
		Crowd->SetComponentTickEnabled(!bPaused);
	}
	SetActorTickEnabled(!bPaused);
}
