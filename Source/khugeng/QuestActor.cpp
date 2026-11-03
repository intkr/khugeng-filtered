// Copyright Epic Games, Inc. All Rights Reserved.

#include "QuestActor.h"

#include "PlayerTelemetrySubsystem.h"
#include "QuestObjectiveActor.h"
#include "Engine/GameInstance.h"
#include "QuestDirectionLibrary.h"
#include "QuestCompassWidget.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Kismet/GameplayStatics.h"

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

	if (bAutoStart)
	{
		StartQuest();
	}
}

void AQuestActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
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

	BuildObjectiveSequence();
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

	GetWorldTimerManager().ClearTimer(DirectionRetryTimer);
	CurrentObjectiveDirection = FText::GetEmpty();
	bQuestActive = false;
	bQuestCompleted = false;
	CurrentObjectiveIndex = INDEX_NONE;
	SelectedObjectives.Reset();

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
	return SelectedObjectives.IsValidIndex(CurrentObjectiveIndex) ? SelectedObjectives[CurrentObjectiveIndex].Get() : nullptr;
}

void AQuestActor::HandleObjectiveCompleted(AQuestObjectiveActor* CompletedObjective)
{
	if (!bQuestActive || CompletedObjective != GetCurrentObjective())
	{
		return;
	}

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

	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UPlayerTelemetrySubsystem* Telemetry = GameInstance->GetSubsystem<UPlayerTelemetrySubsystem>())
		{
			Telemetry->SetObjectiveActor(CurrentObjective);
			Telemetry->SetCurrentObjective(CurrentObjective->ObjectiveId.ToString(), CurrentObjective->ObjectiveName.ToString());
		}
	}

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
