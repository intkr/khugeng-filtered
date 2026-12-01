#include "QuestCompassWidget.h"
#include "QuestActor.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"

void UQuestCompassWidget::SetQuest(AQuestActor* InQuest)
{
	Quest = InQuest;
}

bool UQuestCompassWidget::Initialize()
{
	if (!Super::Initialize())
	{
		return false;
	}
	if (!DirectionText)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("CompassCanvas"));
		WidgetTree->RootWidget = Canvas;
		UBorder* Background = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("CompassBackground"));
		Background->SetBrushColor(FLinearColor(0.015f, 0.025f, 0.04f, 0.8f));
		Background->SetPadding(FMargin(16.f, 8.f));
		Background->SetHorizontalAlignment(HAlign_Center);
		Background->SetVerticalAlignment(VAlign_Center);
		UCanvasPanelSlot* CompassSlot = Canvas->AddChildToCanvas(Background);
		CompassSlot->SetAnchors(FAnchors(0.5f, 0.f));
		CompassSlot->SetAlignment(FVector2D(0.5f, 0.f));
		CompassSlot->SetPosition(FVector2D(0.f, 24.f));
		CompassSlot->SetSize(FVector2D(260.f, 52.f));
		DirectionText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("CompassDirection"));
		FSlateFontInfo Font = DirectionText->GetFont();
		Font.Size = 22;
		DirectionText->SetFont(Font);
		DirectionText->SetColorAndOpacity(FSlateColor(FLinearColor::White));
		DirectionText->SetJustification(ETextJustify::Center);
		Background->SetContent(DirectionText);
		DirectionText->SetText(NSLOCTEXT("QuestCompass", "Waiting", "나침반 준비 중"));
	}
	SetVisibility(ESlateVisibility::HitTestInvisible);
	return true;
}

void UQuestCompassWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (Quest.IsValid() && DirectionText)
	{
		const FText Direction = Quest->GetPlayerFacingDirection();
		if (!Direction.EqualTo(LastDirection))
		{
			LastDirection = Direction;
			DirectionText->SetText(FText::Format(NSLOCTEXT("QuestCompass", "FacingTop", "바라보는 방향  {0}"), Direction));
		}
	}
}
