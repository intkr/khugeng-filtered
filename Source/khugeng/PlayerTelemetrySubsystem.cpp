// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayerTelemetrySubsystem.h"
#include "TelemetrySample.h"
#include "TelemetryControlActor.h"
#include "QuestObjectiveActor.h"
#include "QuestActor.h"
#include "QuestJournalSubsystem.h"
#include "GameFramework/Pawn.h"
#include "Camera/PlayerCameraManager.h"
#include "Misc/Guid.h"

#include "Engine/GameInstance.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "GuidanceResponse/Testing/GuidanceNetworkTestSubsystem.h"

void UPlayerTelemetrySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UPlayerTelemetrySubsystem::Deinitialize()
{
	StopTelemetrySession();
	Super::Deinitialize();
}

void UPlayerTelemetrySubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	if (bSessionActive && RecordingWorld.Get() != World) StopTelemetrySession();
	if (bEnableRecordingControls && (!ControlActor.IsValid() || ControlActor->GetWorld() != World))
	{
		ControlActor = World->SpawnActor<ATelemetryControlActor>();
	}
	if (!bSessionActive)
	{
		if (!bAutoStart || !UGameplayStatics::GetPlayerPawn(World, 0))
		{
			return;
		}
		if (FPlatformTime::Seconds() < NextAutoStartAttemptSeconds) return;
		NextAutoStartAttemptSeconds = FPlatformTime::Seconds() + 5.0;

		if (!StartTelemetrySession())
		{
			return;
		}
	}

	if (FPlatformTime::Seconds() - LastFlushSeconds >= FMath::Max(1.f, FlushIntervalSeconds))
	{
		FlushPendingRows();
		LastFlushSeconds = FPlatformTime::Seconds();
	}
	const float ClampedRate = FMath::Clamp(SamplingRateHz, 5.0f, 10.0f);
	const float SampleInterval = 1.0f / ClampedRate;
	SampleAccumulator += DeltaTime;

	if (SampleAccumulator >= SampleInterval)
	{
		// Never try to recreate missed samples after a slow frame. A catch-up loop
		// can amplify an existing hitch by doing many samples in the next frame.
		SampleAccumulator = FMath::Fmod(SampleAccumulator, SampleInterval);
		RecordSample();
	}
}

TStatId UPlayerTelemetrySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UPlayerTelemetrySubsystem, STATGROUP_Tickables);
}

bool UPlayerTelemetrySubsystem::IsTickable() const
{
	return !IsTemplate();
}

UWorld* UPlayerTelemetrySubsystem::GetTickableGameObjectWorld() const
{
	return GetWorld();
}

bool UPlayerTelemetrySubsystem::StartTelemetrySession()
{
	if (bSessionActive)
	{
		return true;
	}
	if (!GetWorld() || !GetWorld()->IsGameWorld()) return false;

	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Telemetry"));
	if (!IFileManager::Get().MakeDirectory(*Directory, true))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to create directory: %s"), *Directory);
		RecordingError = TEXT("기록 폴더를 만들 수 없습니다.");
		return false;
	}

	FlushPendingRows();
	if (!PendingRows.IsEmpty() || !PendingLostRows.IsEmpty() || !PendingLabelRows.IsEmpty() || !PendingQuestEventRows.IsEmpty()) return false;
	SessionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	const FString Timestamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d_%H%M%S")) + TEXT("_") + SessionId.Left(8);
	CsvFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("telemetry_%s.csv"), *Timestamp));

	if (!FFileHelper::SaveStringToFile(FPlayerTelemetrySample::CsvHeader(), *CsvFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to create CSV: %s"), *CsvFilePath);
		RecordingError = TEXT("전체 CSV를 만들 수 없습니다.");
		CsvFilePath.Reset();
		return false;
	}

	QuestEventsFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("quest_events_%s.csv"), *Timestamp));
	const FString EventHeader = TEXT("timestamp_utc,session_elapsed_seconds,event,quest_id,quest_type,objective_id,npc_id,tracked_quest_id,active_quest_ids,activity_context,player_x_cm,player_y_cm,player_z_cm\n");
	if (!FFileHelper::SaveStringToFile(EventHeader, *QuestEventsFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: cannot create quest event CSV: %s"), *QuestEventsFilePath);
		QuestEventsFilePath.Reset();
	}
	LabelEventsFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("labels_%s.csv"), *Timestamp));
	const FString LabelHeader = TEXT("timestamp_utc,session_elapsed_seconds,event,reason,session_id,lost_segment_id,scenario_id,scenario_condition,scenario_step_index,scenario_phase,objective_id\n");
	if (!FFileHelper::SaveStringToFile(LabelHeader, *LabelEventsFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		RecordingError = TEXT("라벨 파일을 만들 수 없습니다."); return false;
	}
	LostCsvFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("telemetry_%s_lost.csv"), *Timestamp));
	PendingQuestEventRows.Reset();
	RecordingError.Reset();
	RecordingWorld = GetWorld();
	bLostRecording = false; LostSegmentCounter = 0; NextSequence = 0;
	LastFlushSeconds = FPlatformTime::Seconds();
	bSessionActive = true;
	SampleAccumulator = 0.0f;
	SessionStartSeconds = FPlatformTime::Seconds();
	TotalDistanceCentimeters = 0.0;
	bHasPreviousPlayerLocation = false;
	InvalidateNavigationDistance();
	PendingRows.Reset();
	// Reserve several minutes of 10 Hz rows to avoid repeated reallocations.
	PendingRows.Reserve(1024 * 1024);

	UE_LOG(LogTemp, Log, TEXT("Telemetry: recording to %s"), *CsvFilePath);
	return true;
}

void UPlayerTelemetrySubsystem::StopTelemetrySession()
{
	if (!bSessionActive) return;
	if (bLostRecording)
	{
		RecordLabelEvent(TEXT("lost_end"), TEXT("session_stopped"));
		bLostRecording = false;
	}
	FlushPendingRows();
	bSessionActive = false;
	UE_LOG(LogTemp, Log, TEXT("Telemetry: session stopped: %s"), *CsvFilePath);
}

void UPlayerTelemetrySubsystem::SetObjectiveLocation(const FVector& InObjectiveLocation)
{
	ObjectiveActor.Reset();
	ObjectiveLocation = InObjectiveLocation;
	bHasObjectiveLocation = true;
	InvalidateNavigationDistance();
	CurrentObjectiveId.Reset();
	CurrentObjectiveName.Reset();
}

void UPlayerTelemetrySubsystem::SetObjectiveActor(AActor* InObjectiveActor)
{
	ObjectiveActor = InObjectiveActor;
	bHasObjectiveLocation = false;
	InvalidateNavigationDistance();
}

void UPlayerTelemetrySubsystem::SetCurrentObjective(const FString& InObjectiveId, const FString& InObjectiveName)
{
	CurrentObjectiveId = InObjectiveId;
	CurrentObjectiveName = InObjectiveName;
}

void UPlayerTelemetrySubsystem::ClearObjective()
{
	ObjectiveActor.Reset();
	bHasObjectiveLocation = false;
	InvalidateNavigationDistance();
	CurrentObjectiveId.Reset();
	CurrentObjectiveName.Reset();
}

void UPlayerTelemetrySubsystem::SetCurrentQuest(const FString& InQuestName, bool bInCompleted)
{
	CurrentQuestName = InQuestName;
	bCurrentQuestCompleted = bInCompleted;
}

void UPlayerTelemetrySubsystem::SetCurrentQuestCompleted(bool bInCompleted)
{
	bCurrentQuestCompleted = bInCompleted;
}

void UPlayerTelemetrySubsystem::ClearCurrentQuest()
{
	CurrentQuestName.Reset();
	bCurrentQuestCompleted = false;
}

void UPlayerTelemetrySubsystem::RecordSample()
{
	UWorld* World = GetWorld();
	APawn* PlayerPawn = World ? UGameplayStatics::GetPlayerPawn(World, 0) : nullptr;
	APlayerController* PlayerController = World ? UGameplayStatics::GetPlayerController(World, 0) : nullptr;
	if (!PlayerPawn || !PlayerController)
	{
		return;
	}

	const FVector PlayerLocation = PlayerPawn->GetActorLocation();
	if (bHasPreviousPlayerLocation)
	{
		TotalDistanceCentimeters += FVector::Distance(PreviousPlayerLocation, PlayerLocation);
	}
	PreviousPlayerLocation = PlayerLocation;
	bHasPreviousPlayerLocation = true;

	bool bHasObjective = false;
	const FVector CurrentObjectiveLocation = ResolveObjectiveLocation(bHasObjective);
	const double ObjectiveDistance = bHasObjective ? FVector::Distance(PlayerLocation, CurrentObjectiveLocation) : -1.0;
	const double NavigationDistance = bHasObjective
		? ResolveNavigationDistance(PlayerLocation, CurrentObjectiveLocation, PlayerPawn)
		: -1.0;
	const FRotator CameraRotation = PlayerController->PlayerCameraManager
		? PlayerController->PlayerCameraManager->GetCameraRotation()
		: PlayerController->GetControlRotation();
	const double ElapsedSeconds = FPlatformTime::Seconds() - SessionStartSeconds;

	FPlayerTelemetrySample Sample;
	Sample.Utc = FDateTime::UtcNow().ToIso8601();
	Sample.SessionId = SessionId; Sample.Sequence = NextSequence++;
	Sample.Elapsed = ElapsedSeconds; Sample.WorldElapsed = World->GetTimeSeconds();
	Sample.Position = PlayerLocation; Sample.Velocity = PlayerPawn->GetVelocity(); Sample.Camera = CameraRotation;
	Sample.StraightDistance = ObjectiveDistance; Sample.NavDistance = NavigationDistance;
	Sample.TotalDistance = TotalDistanceCentimeters;
	Sample.QuestName = CurrentQuestName; Sample.ObjectiveId = CurrentObjectiveId; Sample.ObjectiveName = CurrentObjectiveName;
	Sample.bQuestCompleted = bCurrentQuestCompleted; Sample.RegionId = CurrentRegionId;
	Sample.bSelfReportedLost = bLostRecording; Sample.LostSegment = bLostRecording ? LostSegmentCounter : 0;
	Sample.NavStatus = bHasObjective ? CachedNavStatus : TEXT("no_objective");
	Sample.NavAge = bHasObjective && bNavigationQueryValid ? FMath::Max(0.0, FPlatformTime::Seconds() - LastNavigationQuerySeconds) : -1;
	Sample.bHasNavGoal = bHasObjective && bHasCachedNavGoal; Sample.NavGoal = CachedNavGoal;
	if (UQuestJournalSubsystem* J = World->GetSubsystem<UQuestJournalSubsystem>())
		if (AQuestActor* Q = J->GetTrackedQuest())
		{
			Sample.QuestId = Q->GetStableQuestId();
			Sample.ScenarioId = Q->GetCurrentScenarioId(); Sample.ScenarioCondition = Q->GetCurrentScenarioCondition();
			Sample.ScenarioStep = Q->bUseScenarioSteps ? Q->CurrentObjectiveIndex : -1;
			Sample.ScenarioPhase = Q->GetCurrentScenarioPhase();
		}
	const FString Row = Sample.ToCsvRow();
	PendingRows += Row;
	if (bLostRecording) PendingLostRows += Row;
	SendSampleToNetwork(Sample.ToJson());
}

void UPlayerTelemetrySubsystem::RecordQuestEvent(const FString& EventName, const FString& QuestId,
	const FString& QuestType, const FString& ObjectiveId, const FString& NPCId,
	const FString& TrackedQuestId, const FString& ActiveQuestIds, const FString& ActivityContext)
{
	APawn* Player = UGameplayStatics::GetPlayerPawn(GetWorld(), 0);
	if (!bSessionActive && (!bAutoStart || !Player || !StartTelemetrySession())) return;
	if (QuestEventsFilePath.IsEmpty()) return;
	const FVector Location = Player ? Player->GetActorLocation() : FVector::ZeroVector;
	PendingQuestEventRows += FString::Printf(TEXT("%s,%.3f,%s,%s,%s,%s,%s,%s,%s,%s,%.3f,%.3f,%.3f\n"),
		*FDateTime::UtcNow().ToIso8601(), FPlatformTime::Seconds() - SessionStartSeconds,
		*EscapeCsv(EventName), *EscapeCsv(QuestId), *EscapeCsv(QuestType), *EscapeCsv(ObjectiveId),
		*EscapeCsv(NPCId), *EscapeCsv(TrackedQuestId), *EscapeCsv(ActiveQuestIds), *EscapeCsv(ActivityContext),
		Location.X, Location.Y, Location.Z);
}

void UPlayerTelemetrySubsystem::SendSampleToNetwork(const FString& Sample)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UGuidanceNetworkTestSubsystem* Subsystem = World->GetSubsystem<UGuidanceNetworkTestSubsystem>();
	if (!Subsystem)
	{
		return;
	}

	Subsystem->SendSample(Sample, SessionId, NextSequence - 1);
}

double UPlayerTelemetrySubsystem::ResolveNavigationDistance(const FVector& PlayerLocation, const FVector& GoalLocation, APawn* PlayerPawn)
{
	const double Now = FPlatformTime::Seconds();
	const double QueryInterval = 1.0 / FMath::Clamp(NavigationQueryRateHz, 0.1f, 10.0f);
	if (bNavigationQueryValid && Now - LastNavigationQuerySeconds < QueryInterval)
	{
		return CachedNavigationDistanceCm;
	}

	bNavigationQueryValid = true;
	LastNavigationQuerySeconds = Now;
	CachedNavigationDistanceCm = -1.0;
	bHasCachedNavGoal = false;
	CachedNavStatus = TEXT("no_nav_data");
	UNavigationSystemV1* Nav = UNavigationSystemV1::GetCurrent(GetWorld());
	if (!Nav || !Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) return -1;
	const AQuestObjectiveActor* Objective = Cast<AQuestObjectiveActor>(ObjectiveActor.Get());
	const FVector Goal = Objective ? Objective->GetNavigationGoalLocation() : GoalLocation;
	const FVector Extent = Objective ? Objective->NavigationProjectionExtent.GetAbs() : FVector(100,100,250);
	FNavLocation StartNav, GoalNav;
	const FNavAgentProperties& Agent = PlayerPawn->GetNavAgentPropertiesRef();
	if (!Nav->ProjectPointToNavigation(PlayerLocation, StartNav, FVector(100,100,250), &Agent))
	{
		CachedNavStatus = TEXT("start_off_navmesh"); return -1;
	}
	if (!Nav->ProjectPointToNavigation(Goal, GoalNav, Extent, &Agent))
	{
		CachedNavStatus = TEXT("goal_off_navmesh"); return -1;
	}
	CachedNavGoal = GoalNav.Location; bHasCachedNavGoal = true;
	const UNavigationPath* Path = Nav->FindPathToLocationSynchronously(GetWorld(), StartNav.Location, GoalNav.Location, PlayerPawn);
	if (!Path || !Path->IsValid()) CachedNavStatus = TEXT("path_failed");
	else if (Path->IsPartial()) CachedNavStatus = TEXT("partial_path");
	else
	{
		CachedNavigationDistanceCm = Path->GetPathLength();
		CachedNavStatus = TEXT("valid");
	}
	return CachedNavigationDistanceCm;
}

void UPlayerTelemetrySubsystem::InvalidateNavigationDistance()
{
	bNavigationQueryValid = false;
	bHasCachedNavGoal = false;
	CachedNavStatus = TEXT("not_queried");
	CachedNavigationDistanceCm = -1.0;
}

bool UPlayerTelemetrySubsystem::AppendBuffer(FString& Buffer, const FString& Path)
{
	if (Buffer.IsEmpty()) return true;
	if (Path.IsEmpty() || !FFileHelper::SaveStringToFile(Buffer, *Path,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
	{
		RecordingError = TEXT("CSV 저장 실패. 저장 공간과 파일 접근 상태를 확인하세요.");
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to write %s"), *Path); return false;
	}
	Buffer.Reset(); return true;
}

void UPlayerTelemetrySubsystem::FlushPendingRows()
{
	bool bOk = AppendBuffer(PendingRows, CsvFilePath);
	bOk &= AppendBuffer(PendingLostRows, LostCsvFilePath);
	bOk &= AppendBuffer(PendingLabelRows, LabelEventsFilePath);
	bOk &= AppendBuffer(PendingQuestEventRows, QuestEventsFilePath);
	if (bOk) RecordingError.Reset();
}

bool UPlayerTelemetrySubsystem::ToggleLostRecording() { return SetLostRecording(!bLostRecording); }

bool UPlayerTelemetrySubsystem::SetLostRecording(bool bEnabled)
{
	if (bEnabled == bLostRecording) return true;
	if (!bSessionActive && (!bEnabled || !StartTelemetrySession())) return false;
	if (bEnabled)
	{
		if (!IFileManager::Get().FileExists(*LostCsvFilePath) &&
			!FFileHelper::SaveStringToFile(FPlayerTelemetrySample::CsvHeader(), *LostCsvFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			RecordingError = TEXT("길 잃음 CSV를 만들 수 없습니다."); return false;
		}
		++LostSegmentCounter; bLostRecording = true;
		RecordLabelEvent(TEXT("lost_start"), TEXT("participant_toggle"));
		RecordSample();
	}
	else
	{
		RecordSample();
		RecordLabelEvent(TEXT("lost_end"), TEXT("participant_toggle"));
		bLostRecording = false;
	}
	FlushPendingRows();
	return RecordingError.IsEmpty();
}

void UPlayerTelemetrySubsystem::RecordLabelEvent(const FString& Event, const FString& Reason, AQuestActor* ContextQuest)
{
	if (!bSessionActive) return;
	AQuestActor* Q = ContextQuest;
	if (!Q && GetWorld()) if (UQuestJournalSubsystem* J = GetWorld()->GetSubsystem<UQuestJournalSubsystem>()) Q = J->GetTrackedQuest();
	const AQuestObjectiveActor* O = Q ? Q->GetCurrentObjective() : nullptr;
	PendingLabelRows += FString::Printf(TEXT("%s,%.6f,%s,%s,%s,%d,%s,%s,%d,%s,%s\n"),
		*EscapeCsv(FDateTime::UtcNow().ToIso8601()), FPlatformTime::Seconds() - SessionStartSeconds,
		*EscapeCsv(Event), *EscapeCsv(Reason), *EscapeCsv(SessionId), bLostRecording ? LostSegmentCounter : 0,
		*EscapeCsv(Q ? Q->GetCurrentScenarioId() : FString()), *EscapeCsv(Q ? Q->GetCurrentScenarioCondition() : FString()),
		Q && Q->bUseScenarioSteps ? Q->CurrentObjectiveIndex : -1,
		*EscapeCsv(Q ? Q->GetCurrentScenarioPhase() : FString()), *EscapeCsv(O ? O->ObjectiveId.ToString() : CurrentObjectiveId));
}

FVector UPlayerTelemetrySubsystem::ResolveObjectiveLocation(bool& bOutHasObjective) const
{
	if (ObjectiveActor.IsValid())
	{
		bOutHasObjective = true;
		return ObjectiveActor->GetActorLocation();
	}

	bOutHasObjective = bHasObjectiveLocation;
	return ObjectiveLocation;
}

FString UPlayerTelemetrySubsystem::EscapeCsv(const FString& Value)
{
	FString Escaped = Value;
	Escaped.ReplaceInline(TEXT("\""), TEXT("\"\""));
	return FString::Printf(TEXT("\"%s\""), *Escaped);
}
