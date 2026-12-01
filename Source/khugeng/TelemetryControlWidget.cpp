#include "TelemetryControlWidget.h"
#include "PlayerTelemetrySubsystem.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"

bool UTelemetryControlWidget::Initialize()
{
	if (!Super::Initialize()) return false;
	if (StatusText) return true;
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>();
	WidgetTree->RootWidget = Canvas;
	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>();
	Panel->SetBrushColor(FLinearColor(.02f, .03f, .05f, .9f));
	Panel->SetPadding(FMargin(14.f));
	UCanvasPanelSlot* PanelSlot = Canvas->AddChildToCanvas(Panel);
	PanelSlot->SetAnchors(FAnchors(0.f, 1.f));
	PanelSlot->SetAlignment(FVector2D(0.f, 1.f));
	PanelSlot->SetPosition(FVector2D(24.f, -24.f));
	PanelSlot->SetSize(FVector2D(410.f, 145.f));
	UVerticalBox* Box = WidgetTree->ConstructWidget<UVerticalBox>();
	Panel->SetContent(Box);
	auto MakeText = [this]()
	{
		UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>();
		FSlateFontInfo Font = Text->GetFont();
		Font.Size = 16;
		Text->SetFont(Font);
		Text->SetAutoWrapText(true);
		return Text;
	};
	StatusText = MakeText();
	Box->AddChildToVerticalBox(StatusText)->SetPadding(FMargin(0, 0, 0, 10));
	UButton* Toggle = WidgetTree->ConstructWidget<UButton>();
	ToggleText = MakeText();
	ToggleText->SetColorAndOpacity(FSlateColor(FLinearColor::Black));
	Toggle->SetContent(ToggleText);
	Toggle->OnClicked.AddDynamic(this, &UTelemetryControlWidget::ToggleRecording);
	Box->AddChildToVerticalBox(Toggle)->SetPadding(FMargin(0, 0, 0, 6));
	UButton* Finish = WidgetTree->ConstructWidget<UButton>();
	UTextBlock* FinishText = MakeText();
	FinishText->SetText(NSLOCTEXT("Telemetry", "FinishButton", "F6 · 기록 종료 / 저장"));
	FinishText->SetColorAndOpacity(FSlateColor(FLinearColor::Black));
	Finish->SetContent(FinishText);
	Finish->OnClicked.AddDynamic(this, &UTelemetryControlWidget::FinishRecording);
	Box->AddChildToVerticalBox(Finish);
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	return true;
}

void UTelemetryControlWidget::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
	Super::NativeTick(Geometry, DeltaTime);
	const UGameInstance* GI = GetGameInstance();
	const UPlayerTelemetrySubsystem* Recorder = GI ? GI->GetSubsystem<UPlayerTelemetrySubsystem>() : nullptr;
	if (!Recorder || !StatusText || !ToggleText) return;
	StatusText->SetText(Recorder->GetRecordingStatusText());
	StatusText->SetColorAndOpacity(FSlateColor(Recorder->HasTelemetrySaveError() ? FLinearColor(1.f,.35f,.3f)
		: Recorder->IsTelemetrySessionActive() ? FLinearColor(.4f,1.f,.65f) : FLinearColor(1.f,.85f,.4f)));
	ToggleText->SetText(Recorder->IsTelemetrySessionActive()
		? NSLOCTEXT("Telemetry", "PauseButton", "Insert · 일시정지")
		: Recorder->IsTelemetrySessionPaused() ? NSLOCTEXT("Telemetry", "ResumeButton", "Insert · 기록 재개")
		: NSLOCTEXT("Telemetry", "StartButton", "Insert · 새 기록 시작"));
}

void UTelemetryControlWidget::ToggleRecording()
{
	if (UGameInstance* GI = GetGameInstance())
		if (UPlayerTelemetrySubsystem* Recorder = GI->GetSubsystem<UPlayerTelemetrySubsystem>()) Recorder->ToggleTelemetryRecording();
}

void UTelemetryControlWidget::FinishRecording()
{
	if (UGameInstance* GI = GetGameInstance())
		if (UPlayerTelemetrySubsystem* Recorder = GI->GetSubsystem<UPlayerTelemetrySubsystem>()) Recorder->StopTelemetrySession();
}
