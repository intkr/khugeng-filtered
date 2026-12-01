#include "TelemetryControlActor.h"
#include "PlayerTelemetrySubsystem.h"
#include "QuestJournalSubsystem.h"
#include "QuestActor.h"
#include "Components/InputComponent.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "InputCoreTypes.h"

ATelemetryControlActor::ATelemetryControlActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = .1f;
	InputPriority = 20;
}

void ATelemetryControlActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0);
	if (!PC || !PC->IsLocalController() || !PC->GetLocalPlayer()) return;
	if (Controller.Get() != PC)
	{
		if (Controller.IsValid()) DisableInput(Controller.Get());
		Controller = PC;
		EnableInput(PC);
		InputComponent->KeyBindings.Reset();
		InputComponent->BindKey(EKeys::BackSpace, IE_Pressed, this, &ATelemetryControlActor::ToggleLost).bExecuteWhenPaused = false;
		InputComponent->BindKey(EKeys::F6, IE_Pressed, this, &ATelemetryControlActor::FinishManualTrial);
		InputComponent->BindKey(EKeys::Insert, IE_Pressed, this, &ATelemetryControlActor::ToggleRecording);
		InputComponent->BindKey(EKeys::F7, IE_Pressed, this, &ATelemetryControlActor::StopRecording);
	}
}

void ATelemetryControlActor::ToggleLost()
{
	if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>()) T->ToggleSelfReportedLost();
	Tick(0);
}

void ATelemetryControlActor::FinishManualTrial()
{
	if (UQuestJournalSubsystem* J = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
		if (AQuestActor* Q = J->GetTrackedQuest()) Q->CompleteManualScenarioStep();
}

void ATelemetryControlActor::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Controller.IsValid()) DisableInput(Controller.Get());
	if (GetGameInstance())
		if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>()) T->StopTelemetrySession();
	Super::EndPlay(Reason);
}

void ATelemetryControlActor::ToggleRecording()
{
	if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>()) T->ToggleTelemetryRecording();
}
void ATelemetryControlActor::StopRecording()
{
	if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>()) T->StopTelemetrySession();
}
