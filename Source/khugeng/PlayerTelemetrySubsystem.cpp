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
#include "GuidanceResponse/Testing/GuidanceNetworkTestSubsystem.h"

namespace PlayerTelemetry
{
	const TCHAR* CsvHeader = TEXT("timestamp_utc,session_elapsed_seconds,player_x_cm,player_y_cm,player_z_cm,objective_distance_cm,nav_path_distance_cm,camera_pitch_deg,camera_yaw_deg,camera_roll_deg,current_quest,current_objective_id,current_objective_name,quest_completed,total_distance_cm\n");
}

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

	UpdateRecordingControls();
	if (!bSessionActive)
	{
		if (bSessionPaused || bAutoStartSuppressed || !bAutoStart || !UGameplayStatics::GetPlayerPawn(World, 0))
		{
			return;
		}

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

	if (!FFileHelper::SaveStringToFile(PlayerTelemetry::CsvHeader, *NewCsvFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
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
	if (bSelfReportedLost) SetSelfReportedLost(false);
	if (bSessionActive || bSessionPaused) RecordControlEvent(TEXT("recording_stopped"));
	bSessionActive = false;
	bSessionPaused = false;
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
	if (PC->WasInputKeyJustPressed(EKeys::BackSpace)) ToggleSelfReportedLost();
	if (PC->WasInputKeyJustPressed(EKeys::Insert)) ToggleTelemetryRecording();
	if (PC->WasInputKeyJustPressed(EKeys::F6)) StopTelemetrySession();
}

void UPlayerTelemetrySubsystem::ToggleSelfReportedLost()
{
	SetSelfReportedLost(!bSelfReportedLost);
}

void UPlayerTelemetrySubsystem::SetSelfReportedLost(bool bLost)
{
	if (bSelfReportedLost == bLost) return;
	bSelfReportedLost = bLost;
	LastSelfReportChangeSeconds = FPlatformTime::Seconds();
	// Preserve explicit labels even during a sampling pause, but never append to a closed session.
	if (bSessionActive || bSessionPaused)
	{
		RecordControlEvent(bLost ? TEXT("lost_self_report_started") : TEXT("lost_self_report_ended"), TEXT("self_report"));
		const bool bFlushed = FlushPendingRows();
		bSaveError = !WriteSessionMetadata(bSessionPaused ? TEXT("paused") : TEXT("recording")) || !bFlushed;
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
	const FRotator CameraRotation = PlayerController->PlayerCameraManager
		? PlayerController->PlayerCameraManager->GetCameraRotation()
		: PlayerController->GetControlRotation();
	const double ElapsedSeconds = FPlatformTime::Seconds() - SessionStartSeconds;

	FVector Velocity = PlayerPawn->GetVelocity();

	PendingRows += FString::Printf(
		TEXT("%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%s,%s,%s,%s,%.3f\n"),
		*FDateTime::UtcNow().ToIso8601(),
		ElapsedSeconds,
		PlayerLocation.X,
		PlayerLocation.Y,
		PlayerLocation.Z,
		ObjectiveDistance,
		NavigationDistance,
		CameraRotation.Pitch,
		CameraRotation.Yaw,
		CameraRotation.Roll,
		*EscapeCsv(CurrentQuestName),
		*EscapeCsv(CurrentObjectiveId),
		*EscapeCsv(CurrentObjectiveName),
		bCurrentQuestCompleted ? TEXT("true") : TEXT("false"),
		TotalDistanceCentimeters);

	++SampleCount;

	// TODO: replace "NetworkTestGoal" with the actual objective ID
	FString Sample = FString::Printf(
		TEXT("\"timestamp\":%.6f,")
		TEXT("\"position\":{\"x\":%.6f,\"y\":%.6f,\"z\":%.6f},")
		TEXT("\"velocity_cm_s\":{\"x\":%.6f,\"y\":%.6f,\"z\":%.6f},")
		TEXT("\"camera_yaw\":%.6f,\"camera_pitch\":%.6f,")
		TEXT("\"region_id\":\"NetworkTestRegion\",\"poi_nav_distance_cm\":{\"NetworkTestGoal\":%.6f}}"),
		GetWorld()->GetTimeSeconds(),
		PlayerLocation.X,
		PlayerLocation.Y,
		PlayerLocation.Z,
		Velocity.X,
		Velocity.Y,
		Velocity.Z,
		CameraRotation.Yaw,
		CameraRotation.Pitch,
		NavigationDistance
	);

	//PendingRows += Sample;
	SendSampleToNetwork(Sample);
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

	Subsystem->SendSample(Sample);
}

double UPlayerTelemetrySubsystem::ResolveNavigationDistance(const FVector& PlayerLocation, const FVector& GoalLocation, APawn* PlayerPawn)
{
	if (const AQuestObjectiveActor* Objective = Cast<AQuestObjectiveActor>(ObjectiveActor.Get()))
	{
		FVector ReachableGoal;
		double RangeDistance;
		return Objective->FindReachableNavigationGoal(PlayerPawn, ReachableGoal, RangeDistance) ? RangeDistance : -1.0;
	}
	const double Now = FPlatformTime::Seconds();
	const double QueryInterval = 1.0 / FMath::Clamp(NavigationQueryRateHz, 0.1f, 10.0f);
	if (bNavigationQueryValid && Now - LastNavigationQuerySeconds < QueryInterval)
	{
		return CachedNavigationDistanceCm;
	}

	bNavigationQueryValid = true;
	LastNavigationQuerySeconds = Now;
	CachedNavigationDistanceCm = -1.0;
	if (UNavigationSystemV1* NavigationSystem = UNavigationSystemV1::GetCurrent(GetWorld()))
	{
		const UNavigationPath* Path = NavigationSystem->FindPathToLocationSynchronously(
			GetWorld(), PlayerLocation, GoalLocation, PlayerPawn);
		if (Path && Path->IsValid() && !Path->IsPartial())
		{
			CachedNavigationDistanceCm = Path->GetPathLength();
		}
	}
	return CachedNavigationDistanceCm;
}

void UPlayerTelemetrySubsystem::InvalidateNavigationDistance()
{
	bNavigationQueryValid = false;
	CachedNavigationDistanceCm = -1.0;
}

bool UPlayerTelemetrySubsystem::FlushPendingRows()
{
	bool bSuccess = true;
	auto Append = [&bSuccess](FString& Rows, const FString& Path)
	{
		if (Rows.IsEmpty()) return;
		if (!Path.IsEmpty() && FFileHelper::SaveStringToFile(Rows, *Path,
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append)) Rows.Reset();
		else
		{
			bSuccess = false;
			UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to append rows: %s"), *Path);
		}
	};
	Append(PendingRows, CsvFilePath);
	Append(PendingQuestEventRows, QuestEventsFilePath);
	bSaveError = !bSuccess;
	return bSuccess;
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
