#include "TelemetryStatusWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/Border.h"

bool UTelemetryStatusWidget::Initialize()
{
	if (!Super::Initialize()) return false;
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>();
	WidgetTree->RootWidget = Canvas;
	Panel = WidgetTree->ConstructWidget<UBorder>();
	Panel->SetPadding(FMargin(12));
	UCanvasPanelSlot* PanelSlot = Canvas->AddChildToCanvas(Panel);
	PanelSlot->SetAnchors(FAnchors(0,1)); PanelSlot->SetAlignment(FVector2D(0,1));
	PanelSlot->SetPosition(FVector2D(28,-125)); PanelSlot->SetSize(FVector2D(420,100));
	StatusText = WidgetTree->ConstructWidget<UTextBlock>();
	FSlateFontInfo Font = StatusText->GetFont(); Font.Size = 18; StatusText->SetFont(Font);
	StatusText->SetAutoWrapText(true);
	StatusText->SetColorAndOpacity(FSlateColor(FLinearColor::White));
	Panel->SetContent(StatusText);
	SetVisibility(ESlateVisibility::HitTestInvisible);
	return true;
}

void UTelemetryStatusWidget::UpdateStatus(bool bRecording, bool bLost, int32 Segment, const FString& Error)
{
	FString Label = !Error.IsEmpty() ? TEXT("기록 오류: ") + Error : (!bRecording ? TEXT("전체 기록 중지") :
		(bLost ? FString::Printf(TEXT("● 길 잃음 기록 ON · 구간 %d\n[Backspace] 길 잃음 기록 종료\n전체 이동 기록도 계속 저장됩니다."), Segment) :
		TEXT("길 잃음 기록 OFF · 전체 기록 중\n[Backspace] 길 잃음 기록 시작")));
	const FText Text = FText::FromString(Label);
	if (!StatusText->GetText().EqualTo(Text)) StatusText->SetText(Text);
	Panel->SetBrushColor(!Error.IsEmpty() || bLost ? FLinearColor(.5f,.025f,.025f,.94f) : FLinearColor(.02f,.06f,.09f,.9f));
}
