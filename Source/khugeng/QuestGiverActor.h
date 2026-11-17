#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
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
private:
	bool PlayNPCAnimation(UAnimSequence* Animation);
};
