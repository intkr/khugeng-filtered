#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"
#include "QuestGiverActor.generated.h"

class AQuestActor;
class USceneComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class UAnimSequence;

/** Place in the park and assign a mesh, dialogue, and one ordered quest. */
UCLASS(Blueprintable)
class KHUGENG_API AQuestGiverActor : public AActor
{
	GENERATED_BODY()
public:
	AQuestGiverActor();
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="NPC|Components")
	TObjectPtr<USceneComponent> SceneRoot;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="NPC|Components")
	TObjectPtr<USkeletalMeshComponent> PersonMesh;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="NPC|Components")
	TObjectPtr<UStaticMeshComponent> StaticPersonMesh;
	// Optional. Leave empty to keep an existing Animation Blueprint in control.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Animation")
	TObjectPtr<UAnimSequence> IdleAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Animation")
	TObjectPtr<UAnimSequence> TalkingAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC")
	FName NPCId = NAME_None;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC")
	FText DisplayName;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Dialogue", meta=(MultiLine=true))
	TArray<FText> DialogueLines;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Dialogue", meta=(MultiLine=true))
	FText InProgressDialogue;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Dialogue", meta=(MultiLine=true))
	FText CompletedDialogue;
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="NPC|Quest")
	TObjectPtr<AQuestActor> QuestToOffer;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Interaction", meta=(ClampMin="50.0", Units="cm"))
	float InteractionDistance = 300.f;
	/** Hidden authoring source for a random encounter; never a second interactable NPC. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Encounter")
	bool bEncounterTemplate = false;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Animation")
	TObjectPtr<UAnimSequence> RunningAnimation;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Performance")
	bool bDistanceAnimationLOD = true;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="NPC|Performance", meta=(ClampMin="500"))
	float AnimationSleepDistance = 6000.f;
	bool IsAvailableForInteraction() const { return !bEncounterTemplate && !bEncounterDeparting && !IsHidden(); }
	void BeginDeparture() { bEncounterDeparting = true; }
	bool IsInConversation() const { return bInConversation; }
	void SetRunning(bool bNewRunning);
	void ApplyAnimationLOD(float Distance);
	UFUNCTION(BlueprintImplementableEvent, Category="NPC|Dialogue")
	void OnConversationStarted();
	UFUNCTION(BlueprintImplementableEvent, Category="NPC|Dialogue")
	void OnConversationEnded();
	UFUNCTION(BlueprintImplementableEvent, Category="NPC|Quest")
	void OnQuestAccepted();
	FName GetStableNPCId() const;
	void NotifyConversationStarted();
	void NotifyConversationEnded();
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
private:
	void UpdateAnimationLOD();
	FTimerHandle AnimationLODTimer;
	bool bInConversation = false;
	bool bRunning = false;
	bool bEncounterDeparting = false;
	bool PlayNPCAnimation(UAnimSequence* Animation);
};
