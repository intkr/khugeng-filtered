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
#include "PlayerTelemetrySubsystem.h"
#include "Engine/GameInstance.h"
#include "Components/SphereComponent.h"

AQuestActor::AQuestActor()
{
	PrimaryActorTick.bCanEverTick = false;
}

void AQuestActor::BeginPlay()
{
	Super::BeginPlay();

	for (AQuestObjectiveActor* Objective : GetConfiguredObjectives())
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
	GetWorldTimerManager().ClearTimer(ScenarioRouteTimer);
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

	FText ScenarioError;
	if (!ValidateScenario(ScenarioError))
	{
		UE_LOG(LogTemp, Warning, TEXT("Scenario invalid: %s"), *ScenarioError.ToString()); return;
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
	GetWorldTimerManager().ClearTimer(ScenarioRouteTimer);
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
	if (bQuestActive) RecordScenarioEvent(TEXT("scenario_aborted"));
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
	GetWorldTimerManager().ClearTimer(ScenarioRouteTimer);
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
	RecordScenarioEvent(TEXT("scenario_step_completed"));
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
	if (bUseScenarioSteps)
	{
		for (const FQuestScenarioStep& Step : ScenarioSteps)
		{
			Step.Objective->OnObjectiveCompleted.AddUniqueDynamic(this, &AQuestActor::HandleObjectiveCompleted);
			Step.Objective->ResetObjective();
			SelectedObjectives.Add(Step.Objective);
		}
		return;
	}
	for (AQuestObjectiveActor* Objective : GetConfiguredObjectives())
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
	GetWorldTimerManager().ClearTimer(ScenarioRouteTimer);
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

	CurrentWaypointIndex = 0;
	bAwaitingScenarioDeparture = false;
	RecordScenarioEvent(TEXT("scenario_step_started"));
	const bool bDirectionReady = CaptureObjectiveDirection();

	// Enabling collision can immediately complete an overlapping objective. Do not
	// overwrite the next objective's telemetry or broadcast a stale objective afterwards.
	if (const FQuestScenarioStep* Step = GetCurrentScenarioStep())
	{
		CurrentObjective->ResetObjective();
		if (Step->Waypoints.IsEmpty()) EnableScenarioDestination();
		else GetWorldTimerManager().SetTimer(ScenarioRouteTimer, this, &AQuestActor::PollScenarioRoute, .1f, true);
	}
	else CurrentObjective->SetObjectiveActive(true);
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
	if (const FQuestScenarioStep* Step = GetCurrentScenarioStep())
	{
		FText Instruction = Step->Instruction;
		if (Instruction.IsEmpty())
		{
			switch (Step->Condition)
			{
			case EQuestScenarioCondition::IntentionalExploration:
				Instruction = NSLOCTEXT("Scenario", "Explore", "주변의 관심 있는 장소를 둘러본 뒤 목적지로 이동하세요."); break;
			case EQuestScenarioCondition::Wayfinding:
				Instruction = NSLOCTEXT("Scenario", "Wayfind", "목적지로 가는 길을 스스로 찾아보세요. 길을 잃었다고 느끼는 동안 Backspace로 기록해 주세요."); break;
			default: Instruction = NSLOCTEXT("Scenario", "Direct", "목적지를 향해 가능한 직접적인 경로로 이동하세요."); break;
			}
		}
		const FText Finish = bAwaitingScenarioDeparture
			? NSLOCTEXT("Scenario", "Depart", "\n현재 목표 영역을 벗어난 뒤 다시 방문해 주세요.")
			: Step->bManualCompletion && CurrentWaypointIndex >= Step->Waypoints.Num()
			? NSLOCTEXT("Scenario", "Finish", "\n관찰을 마치면 [F6]을 누르세요.") : FText::GetEmpty();
		return FText::Format(NSLOCTEXT("Scenario", "Instruction", "{0}\n{1}{2}"), Objective->ObjectiveName, Instruction, Finish);
	}
	if (CurrentObjectiveDirection.IsEmpty())
	{
		return Objective->ObjectiveName;
	}
	return FText::Format(NSLOCTEXT("QuestDirection", "Instruction", "{0}\n목표 시작 위치 기준 방향: {1}"),
		Objective->ObjectiveName, CurrentObjectiveDirection);
}

TArray<AQuestObjectiveActor*> AQuestActor::GetConfiguredObjectives() const
{
	TArray<AQuestObjectiveActor*> Result;
	if (bUseScenarioSteps) { for (const FQuestScenarioStep& S : ScenarioSteps) if (IsValid(S.Objective)) Result.AddUnique(S.Objective); }
	else { for (AQuestObjectiveActor* O : Objectives) Result.Add(O); }
	return Result;
}

bool AQuestActor::ValidateScenario(FText& Reason) const
{
	if (!bUseScenarioSteps) return true;
	TSet<FName> Ids;
	if (ScenarioSteps.IsEmpty()) { Reason = FText::FromString(TEXT("시나리오 단계를 추가하세요.")); return false; }
	for (const FQuestScenarioStep& S : ScenarioSteps)
	{
		if (!IsValid(S.Objective) || S.Objective->GetWorld() != GetWorld() || S.ScenarioId.IsNone() || Ids.Contains(S.ScenarioId))
		{
			Reason = FText::FromString(TEXT("각 단계에 같은 레벨의 목표와 중복되지 않는 Scenario ID가 필요합니다.")); return false;
		}
		Ids.Add(S.ScenarioId);
		if (!S.bManualCompletion && !S.Objective->bCompleteOnPlayerOverlap)
		{
			Reason = FText::FromString(TEXT("자동 완료 단계는 목표의 Complete On Player Overlap을 켜야 합니다.")); return false;
		}
		for (AActor* Point : S.Waypoints) if (!IsValid(Point) || Point->GetWorld() != GetWorld())
		{
			Reason = FText::FromString(TEXT("시나리오 경유점이 비어 있거나 다른 레벨에 있습니다.")); return false;
		}
	}
	return true;
}

const FQuestScenarioStep* AQuestActor::GetCurrentScenarioStep() const
{
	return bUseScenarioSteps && bQuestActive && ScenarioSteps.IsValidIndex(CurrentObjectiveIndex) ? &ScenarioSteps[CurrentObjectiveIndex] : nullptr;
}
FString AQuestActor::GetCurrentScenarioId() const
{
	const FQuestScenarioStep* S = GetCurrentScenarioStep(); return S ? S->ScenarioId.ToString() : FString();
}
FString AQuestActor::GetCurrentScenarioCondition() const
{
	const FQuestScenarioStep* S = GetCurrentScenarioStep(); return S ? QuestScenarioConditionId(S->Condition) : FString();
}
FString AQuestActor::GetCurrentScenarioPhase() const
{
	const FQuestScenarioStep* S = GetCurrentScenarioStep();
	return !S ? FString() : (bAwaitingScenarioDeparture ? TEXT("awaiting_departure") : (CurrentWaypointIndex < S->Waypoints.Num() ? TEXT("waypoints") : (S->bManualCompletion ? TEXT("manual_exploration") : TEXT("destination"))));
}
void AQuestActor::RecordScenarioEvent(const FString& Event)
{
	if (!bUseScenarioSteps) return;
	if (UQuestJournalSubsystem* J = GetWorld()->GetSubsystem<UQuestJournalSubsystem>()) J->RecordEvent(Event, this);
	if (GetGameInstance()) if (UPlayerTelemetrySubsystem* T = GetGameInstance()->GetSubsystem<UPlayerTelemetrySubsystem>())
		T->RecordLabelEvent(Event, FString::Printf(TEXT("%s:waypoint_%d"), *GetCurrentScenarioId(), CurrentWaypointIndex), this);
}
void AQuestActor::PollScenarioRoute()
{
	const FQuestScenarioStep* S = GetCurrentScenarioStep();
	if (!S) { GetWorldTimerManager().ClearTimer(ScenarioRouteTimer); return; }
	APawn* Player = UGameplayStatics::GetPlayerPawn(this,0);
	if (Player && bAwaitingScenarioDeparture)
	{
		const USphereComponent* Sphere = GetCurrentObjective()->CompletionSphere;
		if (FVector::Dist(Player->GetActorLocation(), Sphere->GetComponentLocation()) > Sphere->GetScaledSphereRadius() + 100.f)
		{
			bAwaitingScenarioDeparture = false;
			GetWorldTimerManager().ClearTimer(ScenarioRouteTimer);
			RecordScenarioEvent(TEXT("scenario_departed"));
			GetCurrentObjective()->SetObjectiveActive(true);
		}
		return;
	}
	if (!Player || !S->Waypoints.IsValidIndex(CurrentWaypointIndex)) return;
	AActor* Point = S->Waypoints[CurrentWaypointIndex];
	if (!IsValid(Point)) return; // Do not silently skip a missing research waypoint.
	if (FVector::Dist(Player->GetActorLocation(), Point->GetActorLocation()) <= FMath::Max(25.f,S->WaypointRadiusCm))
	{
		RecordScenarioEvent(TEXT("scenario_waypoint_reached")); ++CurrentWaypointIndex;
		if (CurrentWaypointIndex >= S->Waypoints.Num())
		{
			GetWorldTimerManager().ClearTimer(ScenarioRouteTimer);
			RecordScenarioEvent(TEXT("scenario_route_completed")); EnableScenarioDestination();
		}
	}
}
void AQuestActor::EnableScenarioDestination()
{
	const FQuestScenarioStep* S = GetCurrentScenarioStep();
	if (!S || !IsValid(GetCurrentObjective())) return;
	if (!S->bManualCompletion)
	{
		const APawn* Player = UGameplayStatics::GetPlayerPawn(this,0);
		const USphereComponent* Sphere = GetCurrentObjective()->CompletionSphere;
		// Repeated landmarks must not auto-complete the next trial while the player
		// is still standing inside the previous trial's arrival volume.
		if (S->Waypoints.IsEmpty() && Player && FVector::Dist(Player->GetActorLocation(), Sphere->GetComponentLocation()) <= Sphere->GetScaledSphereRadius() + 100.f)
		{
			bAwaitingScenarioDeparture = true;
			GetWorldTimerManager().SetTimer(ScenarioRouteTimer, this, &AQuestActor::PollScenarioRoute, .1f, true);
		}
		else GetCurrentObjective()->SetObjectiveActive(true);
	}
}
bool AQuestActor::CompleteManualScenarioStep()
{
	const FQuestScenarioStep* S = GetCurrentScenarioStep();
	if (!S || !S->bManualCompletion || CurrentWaypointIndex < S->Waypoints.Num()) return false;
	HandleObjectiveCompleted(GetCurrentObjective()); return true;
}
