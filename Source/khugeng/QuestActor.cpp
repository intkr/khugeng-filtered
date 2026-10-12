// Copyright Epic Games, Inc. All Rights Reserved.

#include "QuestActor.h"

#include "PlayerTelemetrySubsystem.h"
#include "QuestObjectiveActor.h"
#include "Engine/GameInstance.h"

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

		Objective->OnObjectiveCompleted.AddDynamic(this, &AQuestActor::HandleObjectiveCompleted);
		Objective->SetObjectiveActive(false);
	}

	if (bAutoStart)
	{
		StartQuest();
	}
}

void AQuestActor::StartQuest()
{
	if (bQuestActive || bQuestCompleted)
	{
		return;
	}

	bQuestActive = true;
	CurrentObjectiveIndex = 0;

	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UPlayerTelemetrySubsystem* Telemetry = GameInstance->GetSubsystem<UPlayerTelemetrySubsystem>())
		{
			Telemetry->SetCurrentQuest(GetTelemetryQuestName(), false);
		}
	}

	OnQuestStarted.Broadcast();

	if (Objectives.IsEmpty())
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

	bQuestActive = false;
	bQuestCompleted = true;
	CurrentObjectiveIndex = INDEX_NONE;

	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UPlayerTelemetrySubsystem* Telemetry = GameInstance->GetSubsystem<UPlayerTelemetrySubsystem>())
		{
			Telemetry->SetCurrentQuest(GetTelemetryQuestName(), true);
			Telemetry->ClearObjective();
		}
	}

	OnQuestCompleted.Broadcast();
}

void AQuestActor::ResetQuest()
{
	for (AQuestObjectiveActor* Objective : Objectives)
	{
		if (IsValid(Objective))
		{
			Objective->ResetObjective();
		}
	}

	bQuestActive = false;
	bQuestCompleted = false;
	CurrentObjectiveIndex = INDEX_NONE;

	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UPlayerTelemetrySubsystem* Telemetry = GameInstance->GetSubsystem<UPlayerTelemetrySubsystem>())
		{
			Telemetry->ClearObjective();
			Telemetry->ClearCurrentQuest();
		}
	}
}

AQuestObjectiveActor* AQuestActor::GetCurrentObjective() const
{
	return Objectives.IsValidIndex(CurrentObjectiveIndex) ? Objectives[CurrentObjectiveIndex].Get() : nullptr;
}

void AQuestActor::HandleObjectiveCompleted(AQuestObjectiveActor* CompletedObjective)
{
	if (!bQuestActive || CompletedObjective != GetCurrentObjective())
	{
		return;
	}

	++CurrentObjectiveIndex;
	if (!Objectives.IsValidIndex(CurrentObjectiveIndex))
	{
		CompleteQuest();
		return;
	}

	ActivateCurrentObjective();
}

void AQuestActor::ActivateCurrentObjective()
{
	AQuestObjectiveActor* CurrentObjective = GetCurrentObjective();
	if (!IsValid(CurrentObjective))
	{
		UE_LOG(LogTemp, Warning, TEXT("Quest '%s' has an invalid objective at index %d."), *GetTelemetryQuestName(), CurrentObjectiveIndex);
		++CurrentObjectiveIndex;
		if (Objectives.IsValidIndex(CurrentObjectiveIndex))
		{
			ActivateCurrentObjective();
		}
		else
		{
			CompleteQuest();
		}
		return;
	}

	CurrentObjective->SetObjectiveActive(true);

	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UPlayerTelemetrySubsystem* Telemetry = GameInstance->GetSubsystem<UPlayerTelemetrySubsystem>())
		{
			Telemetry->SetObjectiveActor(CurrentObjective);
			Telemetry->SetCurrentObjective(CurrentObjective->ObjectiveId.ToString(), CurrentObjective->ObjectiveName.ToString());
		}
	}

	OnObjectiveChanged.Broadcast(CurrentObjective);
}

FString AQuestActor::GetTelemetryQuestName() const
{
	if (!QuestName.IsEmpty())
	{
		return QuestName.ToString();
	}

	return QuestId.IsNone() ? GetName() : QuestId.ToString();
}
