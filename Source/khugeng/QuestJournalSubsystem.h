#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "QuestJournalSubsystem.generated.h"

class AQuestActor;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FQuestJournalChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FTrackedQuestChanged, AQuestActor*, Quest);

/** Single-player accepted quests; only the tracked quest owns telemetry and guidance. */
UCLASS()
class KHUGENG_API UQuestJournalSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

	UFUNCTION(BlueprintPure, Category="Quest|Journal")
	TArray<AQuestActor*> GetActiveQuests() const;

	UFUNCTION(BlueprintPure, Category="Quest|Journal")
	AQuestActor* GetTrackedQuest() const;

	UFUNCTION(BlueprintPure, Category="Quest|Journal")
	bool CanAcceptQuest(AQuestActor* Quest, FText& Reason) const;

	UFUNCTION(BlueprintCallable, Category="Quest|Journal")
	bool AcceptQuest(AQuestActor* Quest);

	UFUNCTION(BlueprintCallable, Category="Quest|Journal")
	bool TrackQuest(AQuestActor* Quest);

	UFUNCTION(BlueprintCallable, Category="Quest|Journal")
	void CycleTrackedQuest();

	UPROPERTY(BlueprintAssignable, Category="Quest|Journal")
	FQuestJournalChanged OnJournalChanged;

	UPROPERTY(BlueprintAssignable, Category="Quest|Journal")
	FTrackedQuestChanged OnTrackedQuestChanged;

	// Called by QuestActor, including legacy Blueprint StartQuest calls.
	bool CanStartQuest(AQuestActor* Quest, FText& Reason) const;
	void NotifyQuestStarted(AQuestActor* Quest);
	void NotifyObjectiveChanged(AQuestActor* Quest);
	void NotifyQuestCompleted(AQuestActor* Quest);
	/** Consume transient completion banners in order, independently of telemetry recording. */
	FText GetCompletionNotice();
	void NotifyQuestRemoved(AQuestActor* Quest);
	void BeginDialogue(FName NPCId);
	void EndDialogue();
	void RecordEvent(const FString& EventName, AQuestActor* Quest = nullptr);

private:
	void SyncTrackedQuest();
	void ChooseFallbackQuest();
	UPROPERTY(Transient)
	TArray<TObjectPtr<AQuestActor>> ActiveQuests;
	UPROPERTY(Transient)
	TObjectPtr<AQuestActor> TrackedQuest;
	FName DialogueNPCId = NAME_None;
	TArray<FText> CompletionNotices;
	double CompletionNoticeUntil = -1;
};
