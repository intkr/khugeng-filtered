#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "InputCoreTypes.h"
#include "TimerManager.h"
#include "QuestInteractionActor.generated.h"

class AQuestGiverActor;
class APlayerController;
class UQuestInteractionWidget;
class UUserWidget;

/** Place ONE per level. Works with existing player Blueprints without changing their input graph. */
UCLASS(Blueprintable)
class KHUGENG_API AQuestInteractionActor : public AActor
{
	GENERATED_BODY()
public:
	AQuestInteractionActor();
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Input")
	FKey InteractKey = EKeys::E;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Input")
	FKey CycleQuestKey = EKeys::Q;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Input")
	FKey CloseDialogueKey = EKeys::X;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Interaction")
	bool bRequireLineOfSight = true;
	// Optional existing tracker replaced by this actor's journal. Other HUDs stay intact.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Interaction")
	TSubclassOf<UUserWidget> ReplacedTrackerWidgetClass;
	UFUNCTION(BlueprintCallable, Category="Quest|Interaction")
	void Interact();
	UFUNCTION(BlueprintCallable, Category="Quest|Interaction")
	void CloseDialogue();
	UFUNCTION(BlueprintCallable, Category="Quest|Interaction")
	void RejectQuest();
	bool TryStartConversation(AQuestGiverActor* NPC);
	bool IsDialogueOpen() const { return bDialogueOpen; }
	UFUNCTION(BlueprintCallable, Category="Quest|Interaction")
	void CycleQuest();
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
private:
	friend class FQuestEncounterDecisionTest;
	void PollInteraction();
	void UpdateJournalHUD();
	void RefreshDialogue();
	AQuestGiverActor* FindNearbyNPC() const;
	UPROPERTY(Transient) TObjectPtr<UQuestInteractionWidget> HUD;
	UPROPERTY(Transient) TWeakObjectPtr<APlayerController> LocalController;
	UPROPERTY(Transient) TWeakObjectPtr<AQuestGiverActor> NearbyNPC;
	UPROPERTY(Transient) TWeakObjectPtr<AQuestGiverActor> DialogueNPC;
	FTimerHandle PollTimer;
	int32 DialogueIndex = 0;
	bool bOfferVisible = false;
	bool bOwnsInteraction = false;
	bool bDialogueOpen = false;
	bool bInputLockedForDialogue = false;
};
