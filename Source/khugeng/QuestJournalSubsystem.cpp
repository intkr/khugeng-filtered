#include "QuestJournalSubsystem.h"
#include "QuestActor.h"
#include "QuestObjectiveActor.h"
#include "PlayerTelemetrySubsystem.h"
#include "Guidance/GuidanceSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

void UQuestJournalSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	SyncTrackedQuest();
}

TArray<AQuestActor*> UQuestJournalSubsystem::GetActiveQuests() const
{
	TArray<AQuestActor*> Result;
	for (AQuestActor* Quest : ActiveQuests)
	{
		if (IsValid(Quest) && Quest->bQuestActive) Result.Add(Quest);
	}
	return Result;
}

AQuestActor* UQuestJournalSubsystem::GetTrackedQuest() const
{
	return IsValid(TrackedQuest) && TrackedQuest->bQuestActive ? TrackedQuest.Get() : nullptr;
}

bool UQuestJournalSubsystem::CanStartQuest(AQuestActor* Quest, FText& Reason) const
{
	Reason = FText::GetEmpty();
	if (!IsValid(Quest) || Quest->GetWorld() != GetWorld())
	{
		Reason = NSLOCTEXT("QuestJournal", "MissingQuest", "퀘스트가 연결되지 않았습니다.");
		return false;
	}
	if (Quest->bQuestCompleted || Quest->bQuestActive)
	{
		Reason = NSLOCTEXT("QuestJournal", "AlreadyAccepted", "이미 수락했거나 완료한 부탁입니다.");
		return false;
	}
	if (!Quest->ValidateScenario(Reason)) return false;
	// Objective actors carry mutable completion state. Concurrent quests need distinct
	// objective instances, even when they point at the same physical landmark.
	for (AQuestActor* Active : GetActiveQuests())
	{
		for (AQuestObjectiveActor* Objective : Quest->GetConfiguredObjectives())
		{
			if (IsValid(Objective) && Active->SelectedObjectives.Contains(Objective))
			{
				Reason = NSLOCTEXT("QuestJournal", "SharedObjective", "같은 목표를 사용하는 다른 부탁을 먼저 마쳐 주세요.");
				return false;
			}
		}
	}
	return true;
}

bool UQuestJournalSubsystem::CanAcceptQuest(AQuestActor* Quest, FText& Reason) const
{
	if (!CanStartQuest(Quest, Reason)) return false;
	for (AQuestObjectiveActor* Objective : Quest->GetConfiguredObjectives())
	{
		if (IsValid(Objective)) return true;
	}
	Reason = NSLOCTEXT("QuestJournal", "EmptyQuest", "아직 부탁할 일이 준비되지 않았습니다.");
	return false;
}

bool UQuestJournalSubsystem::AcceptQuest(AQuestActor* Quest)
{
	FText Reason;
	if (!CanAcceptQuest(Quest, Reason)) return false;
	Quest->StartQuest();
	if (Quest->bQuestActive) TrackQuest(Quest);
	return Quest->bQuestActive || Quest->bQuestCompleted;
}

bool UQuestJournalSubsystem::TrackQuest(AQuestActor* Quest)
{
	if (!IsValid(Quest) || !Quest->bQuestActive || !ActiveQuests.Contains(Quest)) return false;
	if (TrackedQuest == Quest) { SyncTrackedQuest(); return true; }
	if (IsValid(TrackedQuest)) TrackedQuest->SetTrackingActive(false);
	TrackedQuest = Quest;
	TrackedQuest->SetTrackingActive(true);
	SyncTrackedQuest();
	RecordEvent(TEXT("quest_tracked"), Quest);
	OnTrackedQuestChanged.Broadcast(Quest);
	OnJournalChanged.Broadcast();
	return true;
}

void UQuestJournalSubsystem::CycleTrackedQuest()
{
	const TArray<AQuestActor*> Quests = GetActiveQuests();
	if (Quests.IsEmpty()) return;
	const int32 Index = Quests.IndexOfByKey(GetTrackedQuest());
	TrackQuest(Quests[(Index + 1) % Quests.Num()]);
}

void UQuestJournalSubsystem::NotifyQuestStarted(AQuestActor* Quest)
{
	ActiveQuests.AddUnique(Quest);
	RecordEvent(TEXT("quest_accepted"), Quest);
	if (!GetTrackedQuest()) TrackQuest(Quest);
	OnJournalChanged.Broadcast();
}

void UQuestJournalSubsystem::NotifyObjectiveChanged(AQuestActor* Quest)
{
	if (GetTrackedQuest() == Quest) SyncTrackedQuest();
	RecordEvent(TEXT("objective_activated"), Quest);
	OnJournalChanged.Broadcast();
}

void UQuestJournalSubsystem::NotifyQuestCompleted(AQuestActor* Quest)
{
	if (!IsValid(Quest)) return;
	CompletionNotices.Add(FText::FromString(Quest->GetTelemetryQuestName()));
	RecordEvent(TEXT("quest_completed"), Quest);
	ActiveQuests.Remove(Quest);
	if (TrackedQuest == Quest)
	{
		Quest->SetTrackingActive(false);
		TrackedQuest = nullptr;
		ChooseFallbackQuest();
		if (!GetTrackedQuest())
		{
			if (UGameInstance* GI = GetWorld()->GetGameInstance())
			{
				if (UPlayerTelemetrySubsystem* Telemetry = GI->GetSubsystem<UPlayerTelemetrySubsystem>())
					Telemetry->SetCurrentQuest(Quest->GetTelemetryQuestName(), true);
			}
		}
	}
	OnJournalChanged.Broadcast();
}

FText UQuestJournalSubsystem::GetCompletionNotice()
{
	const double Now = FPlatformTime::Seconds();
	if (!CompletionNotices.IsEmpty() && CompletionNoticeUntil >= 0 && Now >= CompletionNoticeUntil)
	{
		CompletionNotices.RemoveAt(0);
		CompletionNoticeUntil = -1;
	}
	if (CompletionNotices.IsEmpty()) return FText::GetEmpty();
	if (CompletionNoticeUntil < 0) CompletionNoticeUntil = Now + 3.5;
	return FText::Format(NSLOCTEXT("QuestJournal", "MissionComplete", "미션 클리어!\n{0}"), CompletionNotices[0]);
}

void UQuestJournalSubsystem::NotifyQuestRemoved(AQuestActor* Quest)
{
	const bool bWasRegistered = ActiveQuests.Remove(Quest) > 0;
	if (bWasRegistered) RecordEvent(TEXT("quest_removed"), Quest);
	if (TrackedQuest == Quest)
	{
		Quest->SetTrackingActive(false);
		TrackedQuest = nullptr;
		ChooseFallbackQuest();
	}
	OnJournalChanged.Broadcast();
}

void UQuestJournalSubsystem::ChooseFallbackQuest()
{
	const TArray<AQuestActor*> Quests = GetActiveQuests();
	for (AQuestActor* Quest : Quests)
	{
		if (Quest->QuestType == EQuestType::Main) { TrackQuest(Quest); return; }
	}
	if (!Quests.IsEmpty()) { TrackQuest(Quests[0]); return; }
	SyncTrackedQuest();
	RecordEvent(TEXT("free_roam_started"));
	OnTrackedQuestChanged.Broadcast(nullptr);
}

void UQuestJournalSubsystem::SyncTrackedQuest()
{
	AQuestActor* Quest = GetTrackedQuest();
	if (UGuidanceSubsystem* Guidance = GetWorld()->GetSubsystem<UGuidanceSubsystem>())
		Guidance->ConnectToQuestActor(Quest);
	UGameInstance* GI = GetWorld()->GetGameInstance();
	UPlayerTelemetrySubsystem* Telemetry = GI ? GI->GetSubsystem<UPlayerTelemetrySubsystem>() : nullptr;
	if (!Telemetry) return;
	if (!Quest)
	{
		Telemetry->ClearObjective();
		Telemetry->ClearCurrentQuest();
		return;
	}
	Telemetry->SetCurrentQuest(Quest->GetTelemetryQuestName(), false);
	if (AQuestObjectiveActor* Objective = Quest->GetCurrentObjective())
	{
		Telemetry->SetObjectiveActor(Objective);
		Telemetry->SetCurrentObjective(Objective->ObjectiveId.ToString(), Objective->ObjectiveName.ToString());
	}
	else Telemetry->ClearObjective();
}

void UQuestJournalSubsystem::BeginDialogue(FName NPCId)
{
	DialogueNPCId = NPCId;
	RecordEvent(TEXT("dialogue_started"), GetTrackedQuest());
}

void UQuestJournalSubsystem::EndDialogue()
{
	RecordEvent(TEXT("dialogue_ended"), GetTrackedQuest());
	DialogueNPCId = NAME_None;
	RecordEvent(TEXT("activity_resumed"), GetTrackedQuest());
}

void UQuestJournalSubsystem::RecordEvent(const FString& EventName, AQuestActor* Quest)
{
	UGameInstance* GI = GetWorld()->GetGameInstance();
	UPlayerTelemetrySubsystem* Telemetry = GI ? GI->GetSubsystem<UPlayerTelemetrySubsystem>() : nullptr;
	if (!Telemetry) return;
	TArray<FString> IDs;
	for (AQuestActor* Active : GetActiveQuests()) IDs.Add(Active->GetStableQuestId());
	AQuestActor* Tracked = GetTrackedQuest();
	AQuestObjectiveActor* Objective = IsValid(Quest) ? Quest->GetCurrentObjective() : nullptr;
	Telemetry->RecordQuestEvent(EventName,
		IsValid(Quest) ? Quest->GetStableQuestId() : FString(),
		IsValid(Quest) ? (Quest->QuestType == EQuestType::Main ? TEXT("main") : TEXT("side")) : FString(),
		Objective ? Objective->ObjectiveId.ToString() : FString(),
		DialogueNPCId.IsNone() ? FString() : DialogueNPCId.ToString(),
		Tracked ? Tracked->GetStableQuestId() : FString(), FString::Join(IDs, TEXT("|")),
		!DialogueNPCId.IsNone() ? TEXT("dialogue") : (Tracked ? TEXT("quest_navigation") : TEXT("free_roam")));
}
