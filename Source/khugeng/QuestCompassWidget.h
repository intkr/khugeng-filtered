#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "QuestCompassWidget.generated.h"

class AQuestActor;
class UTextBlock;

/** Small, non-interactive compass anchored to the bottom-left of the player screen. */
UCLASS()
class KHUGENG_API UQuestCompassWidget : public UUserWidget
{
	GENERATED_BODY()
public:
	virtual bool Initialize() override;
	void SetQuest(AQuestActor* InQuest);
protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
private:
	UPROPERTY(Transient)
	TWeakObjectPtr<AQuestActor> Quest;
	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> DirectionText;
	FText LastDirection;
};
