// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayerTelemetrySubsystem.h"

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
	Super::Deinitialize();
}

void UPlayerTelemetrySubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld())
	{
		return;
	}

	if (!bSessionActive)
	{
		if (!bAutoStart || !UGameplayStatics::GetPlayerPawn(World, 0))
		{
			return;
		}

		if (!StartTelemetrySession())
		{
			return;
		}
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

	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Telemetry"));
	if (!IFileManager::Get().MakeDirectory(*Directory, true))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to create directory: %s"), *Directory);
		return false;
	}

	const FString Timestamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d_%H%M%S"));
	CsvFilePath = FPaths::Combine(Directory, FString::Printf(TEXT("telemetry_%s.csv"), *Timestamp));

	if (!FFileHelper::SaveStringToFile(PlayerTelemetry::CsvHeader, *CsvFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to create CSV: %s"), *CsvFilePath);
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
	PendingQuestEventRows.Reset();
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
	if (!bSessionActive)
	{
		return;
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
		ObjectiveDistance
	);

	//PendingRows += Sample;
	SendSampleToNetwork(Sample);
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

	Subsystem->SendSample(Sample);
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

void UPlayerTelemetrySubsystem::FlushPendingRows()
{
	if (!PendingQuestEventRows.IsEmpty() && !QuestEventsFilePath.IsEmpty())
	{
		if (FFileHelper::SaveStringToFile(PendingQuestEventRows, *QuestEventsFilePath,
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
			PendingQuestEventRows.Reset();
		else UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to append quest events: %s"), *QuestEventsFilePath);
	}
	if (PendingRows.IsEmpty() || CsvFilePath.IsEmpty())
	{
		return;
	}

	if (!FFileHelper::SaveStringToFile(PendingRows, *CsvFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
	{
		UE_LOG(LogTemp, Error, TEXT("Telemetry: failed to append to CSV: %s"), *CsvFilePath);
		return;
	}

	PendingRows.Reset();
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
