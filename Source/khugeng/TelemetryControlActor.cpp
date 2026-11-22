#include "TelemetryControlActor.h"
#include "TelemetryStatusWidget.h"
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
		if (HUD) HUD->RemoveFromParent();
		Controller = PC;
		EnableInput(PC);
		InputComponent->KeyBindings.Reset();
		InputComponent->BindKey(EKeys::BackSpace, IE_Pressed, this, &ATelemetryControlActor::ToggleLost).bExecuteWhenPaused = false;
		InputComponent->BindKey(EKeys::F6, IE_Pressed, this, &ATelemetryControlActor::FinishManualTrial);
		HUD = CreateWidget<UTelemetryStatusWidget>(PC);
		if (HUD) HUD->AddToPlayerScreen(30);
	}
	if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>())
		if (HUD) HUD->UpdateStatus(T->IsTelemetrySessionActive(), T->IsLostRecording(), T->GetLostSegmentId(), T->GetRecordingError());
}

void ATelemetryControlActor::ToggleLost()
{
	if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>()) T->ToggleLostRecording();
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
	if (HUD) HUD->RemoveFromParent();
	if (GetGameInstance())
		if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>()) T->StopTelemetrySession();
	Super::EndPlay(Reason);
}
