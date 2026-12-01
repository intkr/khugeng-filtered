#include "TelemetryControlWidget.h"
#include "PlayerTelemetrySubsystem.h"
#include "QuestJournalSubsystem.h"
#include "Engine/World.h"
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
	RecordingPanel = Panel;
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
	auto MakeBanner = [&](float Y, int32 FontSize, UBorder*& OutPanel, UTextBlock*& OutText)
	{
		OutPanel = WidgetTree->ConstructWidget<UBorder>();
		OutPanel->SetPadding(FMargin(24.f, 16.f));
		UCanvasPanelSlot* Slot = Canvas->AddChildToCanvas(OutPanel);
		Slot->SetAnchors(FAnchors(.5f, Y));
		Slot->SetAlignment(FVector2D(.5f, .5f));
		Slot->SetPosition(FVector2D::ZeroVector);
		Slot->SetAutoSize(true);
		OutText = MakeText();
		FSlateFontInfo Font = OutText->GetFont();
		Font.Size = FontSize;
		OutText->SetFont(Font);
		OutText->SetJustification(ETextJustify::Center);
		OutText->SetAutoWrapText(false);
		OutText->SetWrapTextAt(520.f);
		OutText->SetShadowOffset(FVector2D(1.f, 2.f));
		OutText->SetShadowColorAndOpacity(FLinearColor::Black);
		OutPanel->SetContent(OutText);
		OutPanel->SetVisibility(ESlateVisibility::Collapsed);
	};
	UBorder* LostPanel; UTextBlock* LostText;
	MakeBanner(.18f, 24, LostPanel, LostText);
	SelfReportPanel = LostPanel; SelfReportText = LostText;
	UBorder* ClearPanel; UTextBlock* ClearText;
	MakeBanner(.5f, 30, ClearPanel, ClearText);
	CompletionPanel = ClearPanel; CompletionText = ClearText;
	CompletionPanel->SetBrushColor(FLinearColor(.025f, .09f, .06f, .96f));
	CompletionText->SetColorAndOpacity(FSlateColor(FLinearColor(.65f, 1.f, .65f)));
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	return true;
}

void UTelemetryControlWidget::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
	Super::NativeTick(Geometry, DeltaTime);
	const UGameInstance* GI = GetGameInstance();
	const UPlayerTelemetrySubsystem* Recorder = GI ? GI->GetSubsystem<UPlayerTelemetrySubsystem>() : nullptr;
	if (!Recorder || !StatusText || !ToggleText) return;
	RecordingPanel->SetVisibility(Recorder->bShowRecordingControls ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	const FText LostMessage = Recorder->GetSelfReportStatusText();
	SelfReportPanel->SetVisibility(LostMessage.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	SelfReportText->SetText(LostMessage);
	SelfReportPanel->SetBrushColor(Recorder->IsSelfReportedLost() ? FLinearColor(.32f, .035f, .02f, .96f) : FLinearColor(.025f, .12f, .06f, .96f));
	SelfReportText->SetColorAndOpacity(FSlateColor(Recorder->IsSelfReportedLost() ? FLinearColor(1.f, .85f, .45f) : FLinearColor(.65f, 1.f, .65f)));
	UQuestJournalSubsystem* Journal = GetWorld() ? GetWorld()->GetSubsystem<UQuestJournalSubsystem>() : nullptr;
	const FText Completed = Journal ? Journal->GetCompletionNotice() : FText::GetEmpty();
	CompletionPanel->SetVisibility(Completed.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	CompletionText->SetText(Completed);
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
