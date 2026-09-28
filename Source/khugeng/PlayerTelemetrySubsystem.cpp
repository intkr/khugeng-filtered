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

namespace PlayerTelemetry
{
	constexpr int32 RowsPerFlush = 20;
	const TCHAR* CsvHeader = TEXT("timestamp_utc,session_elapsed_seconds,player_x_cm,player_y_cm,player_z_cm,objective_distance_cm,camera_pitch_deg,camera_yaw_deg,camera_roll_deg,current_quest,quest_completed,total_distance_cm\n");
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

	while (SampleAccumulator >= SampleInterval)
	{
		SampleAccumulator -= SampleInterval;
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

	bSessionActive = true;
	SampleAccumulator = 0.0f;
	SessionStartSeconds = FPlatformTime::Seconds();
	TotalDistanceCentimeters = 0.0;
	bHasPreviousPlayerLocation = false;
	PendingRows.Reset();
	PendingRowCount = 0;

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
}

void UPlayerTelemetrySubsystem::SetObjectiveActor(AActor* InObjectiveActor)
{
	ObjectiveActor = InObjectiveActor;
	bHasObjectiveLocation = false;
}

void UPlayerTelemetrySubsystem::ClearObjective()
{
	ObjectiveActor.Reset();
	bHasObjectiveLocation = false;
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
	const FRotator CameraRotation = PlayerController->PlayerCameraManager
		? PlayerController->PlayerCameraManager->GetCameraRotation()
		: PlayerController->GetControlRotation();
	const double ElapsedSeconds = FPlatformTime::Seconds() - SessionStartSeconds;

	PendingRows += FString::Printf(
		TEXT("%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%s,%s,%.3f\n"),
		*FDateTime::UtcNow().ToIso8601(),
		ElapsedSeconds,
		PlayerLocation.X,
		PlayerLocation.Y,
		PlayerLocation.Z,
		ObjectiveDistance,
		CameraRotation.Pitch,
		CameraRotation.Yaw,
		CameraRotation.Roll,
		*EscapeCsv(CurrentQuestName),
		bCurrentQuestCompleted ? TEXT("true") : TEXT("false"),
		TotalDistanceCentimeters);

	++PendingRowCount;
	if (PendingRowCount >= PlayerTelemetry::RowsPerFlush)
	{
		FlushPendingRows();
	}
}

void UPlayerTelemetrySubsystem::FlushPendingRows()
{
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
	PendingRowCount = 0;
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
