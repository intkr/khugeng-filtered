// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayerTelemetrySubsystem.h"
#include "QuestObjectiveActor.h"
#include "TelemetryControlWidget.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/Guid.h"
#include "InputCoreTypes.h"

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
#include "EngineUtils.h"
#include "TelemetrySample.h"
#include "TelemetryControlActor.h"
#include "QuestActor.h"
#include "QuestJournalSubsystem.h"
#include "GameFramework/Pawn.h"
#include "Camera/PlayerCameraManager.h"


void UPlayerTelemetrySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UPlayerTelemetrySubsystem::Deinitialize()
{
	StopTelemetrySession();
	if (RecordingControls) RecordingControls->RemoveFromParent();
	RecordingControls = nullptr;
	Super::Deinitialize();
}

void UPlayerTelemetrySubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	if ((bSessionActive || bSessionPaused) && RecordingWorld.Get() != World)
	{
		StopTelemetrySession();
		bAutoStartSuppressed = false;
	}
	if (bEnableRecordingControls && (!ControlActor.IsValid() || ControlActor->GetWorld() != World))
		ControlActor = World->SpawnActor<ATelemetryControlActor>();
	UpdateRecordingControls();
	if (!bSessionActive)
	{
		if (bSessionPaused || bAutoStartSuppressed || !bAutoStart || !UGameplayStatics::GetPlayerPawn(World, 0))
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

	if (FPlatformTime::Seconds() - LastFlushSeconds >= FMath::Clamp(FlushIntervalSeconds, 0.1f, 60.0f))
	{
		const bool bFlushed = FlushPendingRows();
		bSaveError = !WriteSessionMetadata(TEXT("recording")) || !bFlushed;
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
	if (bSessionPaused) return ResumeTelemetrySession();
	bAutoStartSuppressed = true;
	// Never discard rows left over from a failed save when starting another session.
	if (!FlushPendingRows()) return false;
	if (!MetadataFilePath.IsEmpty() && !WriteSessionMetadata(TEXT("completed")))
	{
		bSaveError = true;
		return false;
	}

	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Telemetry"));
	if (!IFileManager::Get().MakeDirectory(*Directory, true))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to create directory: %s"), *Directory);
		bSaveError = true;
		return false;
	}

	const FString NewSessionId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Timestamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d_%H%M%S")) + TEXT("_") + NewSessionId;
	const FString NewCsvFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("telemetry_%s.csv"), *Timestamp));

	if (!FFileHelper::SaveStringToFile(FPlayerTelemetrySample::CsvHeader(), *NewCsvFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to create CSV: %s"), *NewCsvFilePath);
		bSaveError = true;
		return false;
	}

	const FString NewQuestEventsFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("quest_events_%s.csv"), *Timestamp));
	const FString EventHeader = TEXT("timestamp_utc,session_elapsed_seconds,event,quest_id,quest_type,objective_id,npc_id,tracked_quest_id,active_quest_ids,activity_context,player_x_cm,player_y_cm,player_z_cm\n");
	if (!FFileHelper::SaveStringToFile(EventHeader, *NewQuestEventsFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: cannot create quest event CSV: %s"), *NewQuestEventsFilePath);
		IFileManager::Get().Delete(*NewCsvFilePath);
		bSaveError = true;
		return false;
	}
	const FString NewLabelEventsFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("labels_%s.csv"), *Timestamp));
	const FString LabelHeader = TEXT("timestamp_utc,session_elapsed_seconds,event,reason,session_id,lost_segment_id,scenario_id,scenario_condition,scenario_step_index,scenario_phase,objective_id\n");
	if (!FFileHelper::SaveStringToFile(LabelHeader, *NewLabelEventsFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		IFileManager::Get().Delete(*NewCsvFilePath);
		IFileManager::Get().Delete(*NewQuestEventsFilePath);
		RecordingError = TEXT("라벨 파일을 만들 수 없습니다.");
		bSaveError = true;
		return false;
	}
	LabelEventsFilePath = NewLabelEventsFilePath;
	LostCsvFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("telemetry_%s_lost.csv"), *Timestamp));
	RecordingWorld = GetWorld();
	bLostRecording = false; LostSegmentCounter = 0; NextSequence = 0;
	LatestTelemetryJson.Reset();
	RecordingError.Reset();
	SessionId = NewSessionId;
	SessionStartedUtc = FDateTime::UtcNow().ToIso8601();
	SessionParticipantId = ParticipantId;
	SessionScenarioId = ScenarioId;
	SessionTrialNumber = TrialNumber;
	SessionExperimentVersion = ExperimentVersion;
	MetadataFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("session_%s.json"), *Timestamp));
	CsvFilePath = NewCsvFilePath;
	QuestEventsFilePath = NewQuestEventsFilePath;
	PendingQuestEventRows.Reset();
	bSessionActive = true;
	bSessionPaused = false;
	bSelfReportedLost = false;
	LastSelfReportChangeSeconds = -1;
	bAutoStartSuppressed = true;
	SampleCount = 0;
	QuestEventCount = 0;
	LastFlushSeconds = FPlatformTime::Seconds();
	SampleAccumulator = 0.0f;
	SessionStartSeconds = FPlatformTime::Seconds();
	TotalDistanceCentimeters = 0.0;
	bHasPreviousPlayerLocation = false;
	InvalidateNavigationDistance();
	PendingRows.Reset();
	// Reserve several minutes of 10 Hz rows to avoid repeated reallocations.
	PendingRows.Reserve(1024 * 1024);

	RecordControlEvent(TEXT("recording_started"));
	const bool bFlushed = FlushPendingRows();
	bSaveError = !WriteSessionMetadata(TEXT("recording")) || !bFlushed;
	UE_LOG(LogTemp, Log, TEXT("Telemetry: recording to %s"), *CsvFilePath);
	return true;
}

void UPlayerTelemetrySubsystem::StopTelemetrySession()
{
	bAutoStartSuppressed = true;
	if (bLostRecording)
	{
		RecordLabelEvent(TEXT("lost_end"), TEXT("session_stopped"));
		RecordControlEvent(TEXT("lost_self_report_ended"), TEXT("self_report"));
	}
	bLostRecording = false;
	if (bSelfReportedLost) LastSelfReportChangeSeconds = FPlatformTime::Seconds();
	bSelfReportedLost = false;
	if (bSessionActive || bSessionPaused) RecordControlEvent(TEXT("recording_stopped"));
	bSessionActive = false;
	bSessionPaused = false;
	LatestTelemetryJson.Reset();
	bHasPreviousPlayerLocation = false;
	const bool bFlushed = FlushPendingRows();
	bSaveError = !WriteSessionMetadata(bFlushed ? TEXT("completed") : TEXT("save_error")) || !bFlushed;
}

void UPlayerTelemetrySubsystem::PauseTelemetrySession()
{
	if (!bSessionActive) return;
	RecordControlEvent(TEXT("recording_paused"));
	bSessionActive = false;
	bSessionPaused = true;
	LatestTelemetryJson.Reset();
	bAutoStartSuppressed = true;
	bHasPreviousPlayerLocation = false;
	const bool bFlushed = FlushPendingRows();
	bSaveError = !WriteSessionMetadata(TEXT("paused")) || !bFlushed;
}

bool UPlayerTelemetrySubsystem::ResumeTelemetrySession()
{
	if (!bSessionPaused) return StartTelemetrySession();
	bSessionActive = true;
	bSessionPaused = false;
	SampleAccumulator = 0.f;
	bHasPreviousPlayerLocation = false;
	InvalidateNavigationDistance();
	RecordControlEvent(TEXT("recording_resumed"));
	const bool bFlushed = FlushPendingRows();
	bSaveError = !WriteSessionMetadata(TEXT("recording")) || !bFlushed;
	return true;
}

void UPlayerTelemetrySubsystem::ToggleTelemetryRecording()
{
	if (bSessionActive) PauseTelemetrySession();
	else if (bSessionPaused) ResumeTelemetrySession();
	else StartTelemetrySession();
}

FText UPlayerTelemetrySubsystem::GetRecordingStatusText() const
{
	if (bSaveError) return NSLOCTEXT("Telemetry", "SaveError", "저장 오류 · 저장 공간과 파일 권한을 확인해 주세요");
	if (bSessionActive) return NSLOCTEXT("Telemetry", "Recording", "● 기록 중");
	if (bSessionPaused) return NSLOCTEXT("Telemetry", "Paused", "Ⅱ 일시정지 · 기록하지 않는 중");
	return CsvFilePath.IsEmpty()
		? NSLOCTEXT("Telemetry", "Ready", "기록 대기")
		: NSLOCTEXT("Telemetry", "Saved", "✓ 기록 종료 · 저장 완료");
}

void UPlayerTelemetrySubsystem::UpdateRecordingControls()
{
	APlayerController* PC = UGameplayStatics::GetPlayerController(GetWorld(), 0);
	if (!PC || !PC->IsLocalController() || !PC->GetLocalPlayer()) return;
	if (!RecordingControls || RecordingControls->GetWorld() != GetWorld())
	{
		if (RecordingControls) RecordingControls->RemoveFromParent();
		RecordingControls = CreateWidget<UTelemetryControlWidget>(PC);
		if (RecordingControls) RecordingControls->AddToPlayerScreen(100);
	}
}

void UPlayerTelemetrySubsystem::ToggleSelfReportedLost()
{
	SetSelfReportedLost(!bSelfReportedLost);
}

void UPlayerTelemetrySubsystem::SetSelfReportedLost(bool bLost)
{
	if (bSessionActive || bSessionPaused)
	{
		SetLostRecording(bLost);
		return;
	}
	// A closed session is immutable; allow the UI-only indicator to be cleared.
	if (bSelfReportedLost != bLost)
	{
		bSelfReportedLost = bLost;
		LastSelfReportChangeSeconds = FPlatformTime::Seconds();
	}
}

FText UPlayerTelemetrySubsystem::GetSelfReportStatusText() const
{
	if (bSelfReportedLost)
	{
		if (bSessionPaused) return NSLOCTEXT("Telemetry", "LostPaused", "길 잃음 표시 중 · 기록 일시정지\nBackspace · 표시 해제");
		if (!bSessionActive) return NSLOCTEXT("Telemetry", "LostNotRecording", "길 잃음 표시 중 · 기록 꺼짐\nBackspace · 표시 해제");
		return NSLOCTEXT("Telemetry", "LostActive", "길 잃음 표시 중\nBackspace · 표시 해제");
	}
	return LastSelfReportChangeSeconds >= 0 && FPlatformTime::Seconds() - LastSelfReportChangeSeconds < 2.5
		? NSLOCTEXT("Telemetry", "LostCleared", "길 잃음 표시 해제") : FText::GetEmpty();
}

void UPlayerTelemetrySubsystem::RecordControlEvent(const FString& EventName, const FString& Context)
{
	if (QuestEventsFilePath.IsEmpty()) return;
	const APawn* Player = UGameplayStatics::GetPlayerPawn(GetWorld(), 0);
	const FVector Location = Player ? Player->GetActorLocation() : FVector::ZeroVector;
	PendingQuestEventRows += FString::Printf(TEXT("%s,%.3f,%s,,,,,,,%s,%.3f,%.3f,%.3f\n"),
		*FDateTime::UtcNow().ToIso8601(), FPlatformTime::Seconds() - SessionStartSeconds,
		*EscapeCsv(EventName), *EscapeCsv(Context), Location.X, Location.Y, Location.Z);
	++QuestEventCount;
}

bool UPlayerTelemetrySubsystem::WriteSessionMetadata(const FString& Status)
{
	if (MetadataFilePath.IsEmpty()) return true;
	// JSON escaping without adding a new module dependency.
	auto Quote = [](FString Value)
	{
		Value.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
		Value.ReplaceInline(TEXT("\""), TEXT("\\\""));
		FString Escaped;
		for (TCHAR Ch : Value)
		{
			if (Ch < 0x20) Escaped += FString::Printf(TEXT("\\u%04x"), static_cast<uint32>(Ch));
			else Escaped.AppendChar(Ch);
		}
		return TEXT("\"") + Escaped + TEXT("\"");
	};
	const FString Json = FString::Printf(
		TEXT("{\n  \"schema_version\": 1,\n  \"session_id\": %s,\n  \"participant_id\": %s,\n  \"scenario_id\": %s,\n  \"trial_number\": %d,\n  \"experiment_version\": %s,\n")
		TEXT("  \"project_name\": %s,\n  \"engine_version\": %s,\n  \"started_utc\": %s,\n  \"updated_utc\": %s,\n  \"status\": %s,\n")
		TEXT("  \"sampling_rate_hz\": %.3f,\n  \"sample_count\": %lld,\n  \"event_count\": %lld,\n  \"telemetry_file\": %s,\n  \"events_file\": %s,\n  \"clock\": \"monotonic_elapsed_including_pauses\"\n}\n"),
		*Quote(SessionId), *Quote(SessionParticipantId), *Quote(SessionScenarioId), SessionTrialNumber,
		*Quote(SessionExperimentVersion), *Quote(FApp::GetProjectName()), *Quote(FEngineVersion::Current().ToString()),
		*Quote(SessionStartedUtc), *Quote(FDateTime::UtcNow().ToIso8601()), *Quote(Status),
		FMath::Clamp(SamplingRateHz, 5.f, 10.f), static_cast<long long>(SampleCount), static_cast<long long>(QuestEventCount),
		*Quote(FPaths::GetCleanFilename(CsvFilePath)), *Quote(FPaths::GetCleanFilename(QuestEventsFilePath)));
	const FString TemporaryPath = MetadataFilePath + TEXT(".tmp");
	const bool bSaved = FFileHelper::SaveStringToFile(Json, *TemporaryPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		&& IFileManager::Get().Move(*MetadataFilePath, *TemporaryPath, true, true);
	if (!bSaved) UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to save metadata: %s"), *MetadataFilePath);
	return bSaved;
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
	RefreshPoiNavigationDistances(PlayerLocation, PlayerPawn);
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
	Sample.PoiNavDistances = CachedPoiNavDistances;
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
	LatestTelemetryJson = Sample.ToJson();
	++SampleCount;
}

void UPlayerTelemetrySubsystem::RecordQuestEvent(const FString& EventName, const FString& QuestId,
	const FString& QuestType, const FString& ObjectiveId, const FString& NPCId,
	const FString& TrackedQuestId, const FString& ActiveQuestIds, const FString& ActivityContext)
{
	APawn* Player = UGameplayStatics::GetPlayerPawn(GetWorld(), 0);
	if (!bSessionActive && (bSessionPaused || bAutoStartSuppressed || !bAutoStart || !Player || !StartTelemetrySession())) return;
	if (QuestEventsFilePath.IsEmpty()) return;
	const FVector Location = Player ? Player->GetActorLocation() : FVector::ZeroVector;
	PendingQuestEventRows += FString::Printf(TEXT("%s,%.3f,%s,%s,%s,%s,%s,%s,%s,%s,%.3f,%.3f,%.3f\n"),
		*FDateTime::UtcNow().ToIso8601(), FPlatformTime::Seconds() - SessionStartSeconds,
		*EscapeCsv(EventName), *EscapeCsv(QuestId), *EscapeCsv(QuestType), *EscapeCsv(ObjectiveId),
		*EscapeCsv(NPCId), *EscapeCsv(TrackedQuestId), *EscapeCsv(ActiveQuestIds), *EscapeCsv(ActivityContext),
		Location.X, Location.Y, Location.Z);
	++QuestEventCount;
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
	CachedNavigationDistanceCm = MeasureNavigationDistance(ObjectiveActor.Get(), PlayerLocation, GoalLocation, PlayerPawn,
		CachedNavStatus, CachedNavGoal, bHasCachedNavGoal);
	return CachedNavigationDistanceCm;
}

double UPlayerTelemetrySubsystem::MeasureNavigationDistance(AActor* Target, const FVector& PlayerLocation, const FVector& GoalLocation,
	APawn* PlayerPawn, FString& OutStatus, FVector& OutGoal, bool& bOutHasGoal)
{
	OutStatus = TEXT("no_nav_data");
	bOutHasGoal = false;
	double Distance = -1.0;
	UNavigationSystemV1* Nav = UNavigationSystemV1::GetCurrent(GetWorld());
	if (!Nav || !Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) || !PlayerPawn) return -1;
	const AQuestObjectiveActor* Objective = Cast<AQuestObjectiveActor>(Target);
	if (Objective && !Objective->bUseNavigationGoal)
	{
		if (Objective->FindReachableNavigationGoal(PlayerPawn, OutGoal, Distance, true))
		{
			bOutHasGoal = true;
		}
		OutStatus = Objective->GetNavigationPathStatus();
		return Distance;
	}
	const FVector Goal = Objective ? Objective->GetNavigationGoalLocation() : GoalLocation;
	const FVector Extent = Objective ? Objective->NavigationProjectionExtent.GetAbs() : FVector(100,100,250);
	FNavLocation StartNav, GoalNav;
	const FNavAgentProperties& Agent = PlayerPawn->GetNavAgentPropertiesRef();
	if (!Nav->ProjectPointToNavigation(PlayerLocation, StartNav, FVector(100,100,250), &Agent))
	{
		OutStatus = TEXT("start_off_navmesh"); return -1;
	}
	if (!Nav->ProjectPointToNavigation(Goal, GoalNav, Extent, &Agent))
	{
		OutStatus = TEXT("goal_off_navmesh"); return -1;
	}
	OutGoal = GoalNav.Location; bOutHasGoal = true;
	const UNavigationPath* Path = Nav->FindPathToLocationSynchronously(GetWorld(), StartNav.Location, GoalNav.Location, PlayerPawn);
	if (!Path || !Path->IsValid()) OutStatus = TEXT("path_failed");
	else if (Path->IsPartial()) OutStatus = TEXT("partial_path");
	else
	{
		Distance = Path->GetPathLength();
		OutStatus = TEXT("valid");
	}
	return Distance;
}

void UPlayerTelemetrySubsystem::RefreshPoiNavigationDistances(const FVector& PlayerLocation, APawn* PlayerPawn)
{
	const double Now = FPlatformTime::Seconds();
	const double QueryInterval = 1.0 / FMath::Clamp(NavigationQueryRateHz, 0.1f, 10.0f);
	if (bPoiNavigationValid && Now - LastPoiNavigationQuerySeconds < QueryInterval)
	{
		return;
	}
	bPoiNavigationValid = true;
	LastPoiNavigationQuerySeconds = Now;
	CachedPoiNavDistances.Reset();

	UWorld* World = GetWorld();
	if (!World || !PlayerPawn) return;

	// Path queries are synchronous on the game thread and expensive, so only the POIs closest in a
	// straight line are queried, nearest first, capped at MaxPoiNavQueriesPerRefresh per refresh.
	struct FPoiCandidate { AQuestObjectiveActor* Poi; FString Id; double StraightCm; };
	TArray<FPoiCandidate> Candidates;
	for (TActorIterator<AQuestObjectiveActor> It(World); It; ++It)
	{
		AQuestObjectiveActor* Poi = *It;
		const FString PoiId = Poi->ObjectiveId.ToString();
		if (PoiId.IsEmpty()) continue;
		Candidates.Add({Poi, PoiId, FVector::Distance(PlayerLocation, Poi->GetActorLocation())});
	}
	Candidates.Sort([](const FPoiCandidate& A, const FPoiCandidate& B) { return A.StraightCm < B.StraightCm; });

	int32 Queries = 0;
	for (const FPoiCandidate& C : Candidates)
	{
		double Distance = -1.0;
		if (C.Poi == ObjectiveActor.Get())
		{
			// Same query as the CSV objective value: reuse it, no extra path query.
			Distance = CachedNavigationDistanceCm;
		}
		else if (Queries < MaxPoiNavQueriesPerRefresh)
		{
			++Queries;
			FString Status;
			FVector Goal = FVector::ZeroVector;
			bool bHasGoal = false;
			Distance = MeasureNavigationDistance(C.Poi, PlayerLocation, C.Poi->GetActorLocation(), PlayerPawn, Status, Goal, bHasGoal);
		}
		else
		{
			continue;
		}
		// Failed queries are omitted, never zero-filled.
		if (Distance >= 0) CachedPoiNavDistances.Add(C.Id, Distance);
	}
}

void UPlayerTelemetrySubsystem::InvalidateNavigationDistance()
{
	bNavigationQueryValid = false;
	bPoiNavigationValid = false;
	bHasCachedNavGoal = false;
	CachedNavStatus = TEXT("not_queried");
	CachedNavigationDistanceCm = -1.0;
}

bool UPlayerTelemetrySubsystem::FlushPendingRows()
{
	bool bOk = AppendBuffer(PendingRows, CsvFilePath);
	bOk &= AppendBuffer(PendingLostRows, LostCsvFilePath);
	bOk &= AppendBuffer(PendingLabelRows, LabelEventsFilePath);
	bOk &= AppendBuffer(PendingQuestEventRows, QuestEventsFilePath);
	if (bOk) RecordingError.Reset();
	bSaveError = !bOk;
	return bOk;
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

bool UPlayerTelemetrySubsystem::ToggleLostRecording() { return SetLostRecording(!bLostRecording); }

bool UPlayerTelemetrySubsystem::SetLostRecording(bool bEnabled)
{
	if (bEnabled == bLostRecording) return true;
	if (!bSessionActive && !bSessionPaused && (!bEnabled || !StartTelemetrySession())) return false;
	if (bEnabled)
	{
		if (!IFileManager::Get().FileExists(*LostCsvFilePath) &&
			!FFileHelper::SaveStringToFile(FPlayerTelemetrySample::CsvHeader(), *LostCsvFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			RecordingError = TEXT("길 잃음 CSV를 만들 수 없습니다."); bSaveError = true; return false;
		}
		++LostSegmentCounter; bLostRecording = true;
		RecordLabelEvent(TEXT("lost_start"), TEXT("participant_toggle"));
		if (bSessionActive) RecordSample();
	}
	else
	{
		if (bSessionActive) RecordSample();
		RecordLabelEvent(TEXT("lost_end"), TEXT("participant_toggle"));
		bLostRecording = false;
	}
	bSelfReportedLost = bLostRecording;
	LastSelfReportChangeSeconds = FPlatformTime::Seconds();
	RecordControlEvent(bEnabled ? TEXT("lost_self_report_started") : TEXT("lost_self_report_ended"), TEXT("self_report"));
	const bool bFlushed = FlushPendingRows();
	bSaveError = !WriteSessionMetadata(bSessionPaused ? TEXT("paused") : TEXT("recording")) || !bFlushed;
	return !bSaveError;
}

void UPlayerTelemetrySubsystem::RecordLabelEvent(const FString& Event, const FString& Reason, AQuestActor* ContextQuest)
{
	if (!bSessionActive && !(bSessionPaused && (Event == TEXT("lost_start") || Event == TEXT("lost_end")))) return;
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
