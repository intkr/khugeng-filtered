#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "QuestInteractionWidget.generated.h"

class UBorder;
class UTextBlock;

/** Keyboard-operated default HUD; no separate Widget Blueprint is required. */
UCLASS()
class KHUGENG_API UQuestInteractionWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	virtual bool Initialize() override;
	void UpdateJournal(const FText& Text);
	void UpdatePrompt(const FText& Text);
	void ShowDialogue(const FText& Name, const FText& Text);
	void HideDialogue();
private:
	UPROPERTY(Transient) TObjectPtr<UTextBlock> JournalText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PromptText;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DialogueName;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> DialogueText;
	UPROPERTY(Transient) TObjectPtr<UBorder> DialoguePanel;
};
