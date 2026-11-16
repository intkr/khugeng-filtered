// Copyright Epic Games, Inc. All Rights Reserved.

#include "QuestActor.h"

#include "QuestObjectiveActor.h"
#include "Engine/World.h"
#include "QuestDirectionLibrary.h"
#include "QuestCompassWidget.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Kismet/GameplayStatics.h"
#include "QuestJournalSubsystem.h"
#include "QuestGiverActor.h"
#include "EngineUtils.h"

AQuestActor::AQuestActor()
{
	PrimaryActorTick.bCanEverTick = false;
}

void AQuestActor::BeginPlay()
{
	Super::BeginPlay();

	for (AQuestObjectiveActor* Objective : Objectives)
	{
		if (!IsValid(Objective))
		{
			continue;
		}

		Objective->SetObjectiveActive(false);
	}

	// An NPC-owned quest must wait for explicit acceptance, including old placed
	// instances that serialized bAutoStart=true before the NPC workflow existed.
	bool bOfferedByNPC = false;
	for (TActorIterator<AQuestGiverActor> It(GetWorld()); It; ++It)
	{
		if (It->QuestToOffer == this) { bOfferedByNPC = true; break; }
	}
	if (bAutoStart && !bOfferedByNPC)
	{
		StartQuest();
	}
}

void AQuestActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (EndPlayReason == EEndPlayReason::Destroyed)
	{
		if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
			Journal->NotifyQuestRemoved(this);
	}
	GetWorldTimerManager().ClearTimer(DirectionRetryTimer);
	if (CompassWidget)
	{
		CompassWidget->RemoveFromParent();
		CompassWidget = nullptr;
	}
	Super::EndPlay(EndPlayReason);
}

void AQuestActor::StartQuest()
{
	if (bQuestActive || bQuestCompleted)
	{
		return;
	}
	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
	{
		FText Reason;
		if (!Journal->CanStartQuest(this, Reason))
		{
			UE_LOG(LogTemp, Warning, TEXT("Cannot start quest '%s': %s"), *GetStableQuestId(), *Reason.ToString());
			return;
		}
	}

	BuildObjectiveSequence();
	bQuestActive = true;
	CurrentObjectiveIndex = 0;

	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
		Journal->NotifyQuestStarted(this);

	OnQuestStarted.Broadcast();

	if (SelectedObjectives.IsEmpty())
	{
		CompleteQuest();
		return;
	}

	ActivateCurrentObjective();
}

void AQuestActor::CompleteQuest()
{
	if (bQuestCompleted)
	{
		return;
	}

	if (AQuestObjectiveActor* CurrentObjective = GetCurrentObjective())
	{
		CurrentObjective->SetObjectiveActive(false);
	}

	GetWorldTimerManager().ClearTimer(DirectionRetryTimer);
	CurrentObjectiveDirection = FText::GetEmpty();
	bQuestActive = false;
	bQuestCompleted = true;
	CurrentObjectiveIndex = INDEX_NONE;

	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
		Journal->NotifyQuestCompleted(this);

	OnQuestCompleted.Broadcast();
}

void AQuestActor::ResetQuest()
{
	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
		Journal->NotifyQuestRemoved(this);
	for (AQuestObjectiveActor* Objective : SelectedObjectives)
	{
		if (IsValid(Objective))
		{
			bool bInUseByAnotherQuest = false;
			if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
			{
				for (AQuestActor* Other : Journal->GetActiveQuests())
				{
					if (Other != this && Other->SelectedObjectives.Contains(Objective)) { bInUseByAnotherQuest = true; break; }
				}
			}
			if (!bInUseByAnotherQuest) Objective->ResetObjective();
		}
	}

	GetWorldTimerManager().ClearTimer(DirectionRetryTimer);
	CurrentObjectiveDirection = FText::GetEmpty();
	bQuestActive = false;
	bQuestCompleted = false;
	CurrentObjectiveIndex = INDEX_NONE;
	SelectedObjectives.Reset();
}

AQuestObjectiveActor* AQuestActor::GetCurrentObjective() const
{
	return SelectedObjectives.IsValidIndex(CurrentObjectiveIndex) ? SelectedObjectives[CurrentObjectiveIndex].Get() : nullptr;
}

void AQuestActor::HandleObjectiveCompleted(AQuestObjectiveActor* CompletedObjective)
{
	if (!bQuestActive || CompletedObjective != GetCurrentObjective())
	{
		return;
	}

	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
		Journal->RecordEvent(TEXT("objective_completed"), this);
	++CurrentObjectiveIndex;
	if (!SelectedObjectives.IsValidIndex(CurrentObjectiveIndex))
	{
		CompleteQuest();
		return;
	}

	ActivateCurrentObjective();
}

void AQuestActor::BuildObjectiveSequence()
{
	SelectedObjectives.Reset();
	for (AQuestObjectiveActor* Objective : Objectives)
	{
		if (!IsValid(Objective))
		{
			continue;
		}

		Objective->OnObjectiveCompleted.AddUniqueDynamic(this, &AQuestActor::HandleObjectiveCompleted);
		Objective->ResetObjective();
		SelectedObjectives.AddUnique(Objective);
	}

	if (!bUseRandomObjectives)
	{
		return;
	}

	const int32 RequestedCount = FMath::Max(1, RandomObjectiveCount);
	const int32 SelectionCount = FMath::Min(RequestedCount, SelectedObjectives.Num());
	if (SelectionCount < RequestedCount)
	{
		UE_LOG(LogTemp, Warning, TEXT("Quest '%s' requested %d random objectives, but only %d valid distinct candidates are available."),
			*GetTelemetryQuestName(), RequestedCount, SelectionCount);
	}

	// Partial Fisher-Yates shuffle: sample without replacement, including random visit order.
	for (int32 Index = 0; Index < SelectionCount; ++Index)
	{
		const int32 RandomIndex = FMath::RandRange(Index, SelectedObjectives.Num() - 1);
		SelectedObjectives.Swap(Index, RandomIndex);
	}
	SelectedObjectives.SetNum(SelectionCount);
}

void AQuestActor::ActivateCurrentObjective()
{
	GetWorldTimerManager().ClearTimer(DirectionRetryTimer);
	CurrentObjectiveDirection = FText::GetEmpty();
	AQuestObjectiveActor* CurrentObjective = GetCurrentObjective();
	if (!IsValid(CurrentObjective))
	{
		UE_LOG(LogTemp, Warning, TEXT("Quest '%s' has an invalid objective at index %d."), *GetTelemetryQuestName(), CurrentObjectiveIndex);
		++CurrentObjectiveIndex;
		if (SelectedObjectives.IsValidIndex(CurrentObjectiveIndex))
		{
			ActivateCurrentObjective();
		}
		else
		{
			CompleteQuest();
		}
		return;
	}

	if (UQuestJournalSubsystem* Journal = GetWorld()->GetSubsystem<UQuestJournalSubsystem>())
		Journal->NotifyObjectiveChanged(this);

	const bool bDirectionReady = CaptureObjectiveDirection();

	// Enabling collision can immediately complete an overlapping objective. Do not
	// overwrite the next objective's telemetry or broadcast a stale objective afterwards.
	CurrentObjective->SetObjectiveActive(true);
	if (bQuestActive && GetCurrentObjective() == CurrentObjective)
	{
		if (bDirectionReady)
		{
			EnsureCompass();
			OnObjectiveDirectionReady.Broadcast();
		}
		else
		{
			GetWorldTimerManager().SetTimer(DirectionRetryTimer, this, &AQuestActor::RetryObjectiveDirection, 0.1f, true);
		}
		if (bQuestActive && GetCurrentObjective() == CurrentObjective)
		{
			OnObjectiveChanged.Broadcast(CurrentObjective);
		}
	}
}

FString AQuestActor::GetTelemetryQuestName() const
{
	if (!QuestName.IsEmpty())
	{
		return QuestName.ToString();
	}

	return QuestId.IsNone() ? GetName() : QuestId.ToString();
}


bool AQuestActor::CaptureObjectiveDirection()
{
	const APawn* Player = UGameplayStatics::GetPlayerPawn(this, 0);
	const AQuestObjectiveActor* Objective = GetCurrentObjective();
	if (!IsValid(Player) || !IsValid(Objective))
	{
		return false;
	}
	CurrentObjectiveDirection = UQuestDirectionLibrary::DirectionBetweenLocations(
		Player->GetActorLocation(), Objective->GetActorLocation(), NorthYawDegrees);
	return true;
}

void AQuestActor::RetryObjectiveDirection()
{
	if (!bQuestActive || !IsValid(GetCurrentObjective()))
	{
		GetWorldTimerManager().ClearTimer(DirectionRetryTimer);
		return;
	}
	if (CaptureObjectiveDirection())
	{
		GetWorldTimerManager().ClearTimer(DirectionRetryTimer);
		EnsureCompass();
		OnObjectiveDirectionReady.Broadcast();
	}
}

void AQuestActor::EnsureCompass()
{
	if (!bIsTracked) return;
	APlayerController* Player = UGameplayStatics::GetPlayerController(this, 0);
	if (bShowCompass && !CompassWidget && Player && Player->IsLocalController() && Player->GetLocalPlayer())
	{
		CompassWidget = CreateWidget<UQuestCompassWidget>(Player);
		if (CompassWidget)
		{
			CompassWidget->SetQuest(this);
			CompassWidget->AddToPlayerScreen(10);
		}
	}
}

void AQuestActor::SetTrackingActive(bool bTracked)
{
	bIsTracked = bTracked;
	if (!bTracked && CompassWidget)
	{
		CompassWidget->RemoveFromParent();
		CompassWidget = nullptr;
	}
	else if (bTracked) EnsureCompass();
}

FString AQuestActor::GetStableQuestId() const
{
	return QuestId.IsNone() ? GetName() : QuestId.ToString();
}

FText AQuestActor::GetPlayerFacingDirection() const
{
	const APlayerController* Player = UGameplayStatics::GetPlayerController(this, 0);
	if (!Player)
	{
		return FText::GetEmpty();
	}
	const float Yaw = Player->PlayerCameraManager
		? Player->PlayerCameraManager->GetCameraRotation().Yaw : Player->GetControlRotation().Yaw;
	return UQuestDirectionLibrary::CompassDirectionFromYaw(Yaw, NorthYawDegrees);
}

FText AQuestActor::GetCurrentObjectiveInstruction() const
{
	if (bQuestCompleted)
	{
		return NSLOCTEXT("QuestDirection", "Completed", "퀘스트 완료");
	}
	const AQuestObjectiveActor* Objective = GetCurrentObjective();
	if (!IsValid(Objective))
	{
		return NSLOCTEXT("QuestDirection", "NoObjective", "목표 없음");
	}
	if (CurrentObjectiveDirection.IsEmpty())
	{
		return Objective->ObjectiveName;
	}
	return FText::Format(NSLOCTEXT("QuestDirection", "Instruction", "{0}\n목표 시작 위치 기준 방향: {1}"),
		Objective->ObjectiveName, CurrentObjectiveDirection);
}
