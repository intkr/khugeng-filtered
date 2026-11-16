#include "QuestInteractionWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

namespace QuestHUD
{
	void SetText(UTextBlock* Widget, const FText& Text)
	{
		if (Widget && !Widget->GetText().EqualTo(Text)) Widget->SetText(Text);
	}
}

bool UQuestInteractionWidget::Initialize()
{
	if (!Super::Initialize()) return false;
	if (JournalText) return true;
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>();
	WidgetTree->RootWidget = Canvas;
	auto MakeText = [this](int32 Size)
	{
		UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>();
		FSlateFontInfo Font = Text->GetFont();
		Font.Size = Size;
		Text->SetFont(Font);
		Text->SetColorAndOpacity(FSlateColor(FLinearColor::White));
		Text->SetAutoWrapText(true);
		return Text;
	};
	auto MakePanel = [this, Canvas](FVector2D Anchor, FVector2D Alignment, FVector2D Position, FVector2D Size)
	{
		UBorder* Panel = WidgetTree->ConstructWidget<UBorder>();
		Panel->SetBrushColor(FLinearColor(.02f,.03f,.05f,.88f));
		Panel->SetPadding(FMargin(18.f));
		UCanvasPanelSlot* PanelSlot = Canvas->AddChildToCanvas(Panel);
		PanelSlot->SetAnchors(FAnchors(Anchor.X, Anchor.Y));
		PanelSlot->SetAlignment(Alignment);
		PanelSlot->SetPosition(Position);
		PanelSlot->SetSize(Size);
		return Panel;
	};
	UBorder* JournalPanel = MakePanel(FVector2D(1,0), FVector2D(1,0), FVector2D(-28,28), FVector2D(430,300));
	JournalText = MakeText(19);
	JournalPanel->SetContent(JournalText);
	PromptText = MakeText(20);
	PromptText->SetJustification(ETextJustify::Center);
	UCanvasPanelSlot* PromptSlot = Canvas->AddChildToCanvas(PromptText);
	PromptSlot->SetAnchors(FAnchors(.5f,1.f));
	PromptSlot->SetAlignment(FVector2D(.5f,1.f));
	PromptSlot->SetPosition(FVector2D(0,-25));
	PromptSlot->SetSize(FVector2D(650,40));
	DialoguePanel = MakePanel(FVector2D(.5f,1),FVector2D(.5f,1),FVector2D(0,-82),FVector2D(700,270));
	UVerticalBox* DialogueBox = WidgetTree->ConstructWidget<UVerticalBox>();
	DialoguePanel->SetContent(DialogueBox);
	DialogueName = MakeText(23);
	DialogueName->SetColorAndOpacity(FSlateColor(FLinearColor(.95f,.8f,.4f)));
	DialogueBox->AddChildToVerticalBox(DialogueName)->SetPadding(FMargin(0,0,0,12));
	DialogueText = MakeText(20);
	DialogueBox->AddChildToVerticalBox(DialogueText);
	HideDialogue();
	SetVisibility(ESlateVisibility::HitTestInvisible);
	return true;
}

void UQuestInteractionWidget::UpdateJournal(const FText& Text) { QuestHUD::SetText(JournalText, Text); }
void UQuestInteractionWidget::UpdatePrompt(const FText& Text) { QuestHUD::SetText(PromptText, Text); }
void UQuestInteractionWidget::ShowDialogue(const FText& Name, const FText& Text)
{
	QuestHUD::SetText(DialogueName,Name);
	QuestHUD::SetText(DialogueText,Text);
	DialoguePanel->SetVisibility(ESlateVisibility::HitTestInvisible);
}
void UQuestInteractionWidget::HideDialogue()
{
	if (DialoguePanel) DialoguePanel->SetVisibility(ESlateVisibility::Collapsed);
}
