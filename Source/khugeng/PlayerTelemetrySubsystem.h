// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "PlayerTelemetrySubsystem.generated.h"

class AActor;
class APawn;
class AQuestActor;
class ATelemetryControlActor;
class UTelemetryControlWidget;

/**
 * Automatically records local-player navigation telemetry to CSV.
 *
 * Files are written to Saved/Telemetry. Quest and objective data can be
 * supplied from Blueprint without coupling the recorder to a quest system.
 */
UCLASS(Config=Game, DefaultConfig)
class KHUGENG_API UPlayerTelemetrySubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override;
	virtual bool IsTickableWhenPaused() const override { return false; }
	virtual UWorld* GetTickableGameObjectWorld() const override;

	/** Sampling frequency in samples per second. Values are clamped to 5-10 Hz. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry", meta=(ClampMin="5.0", ClampMax="10.0"))
	float SamplingRateHz = 10.0f;

	/** Automatically begin a new CSV session when a playable world is available. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry")
	bool bAutoStart = true;

	/** Maximum navigation path queries per second; CSV samples reuse the last result. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|Objective", meta=(ClampMin="0.1", ClampMax="10.0"))
	float NavigationQueryRateHz = 1.0f;

	/** Upper bound on NavMesh path queries for non-objective POIs per refresh. Nearest-first by straight line. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|Objective", meta=(ClampMin="0", ClampMax="50"))
	int32 MaxPoiNavQueriesPerRefresh = 3;

	/** Session identifiers are captured when a new recording starts. */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|Session")
	FString ParticipantId;
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|Session")
	FString ScenarioId;
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|Session")
	int32 TrialNumber = 1;
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|Session")
	FString ExperimentVersion = TEXT("unversioned");
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry", meta=(ClampMin="0.1", ClampMax="60.0"))
	float FlushIntervalSeconds = 2.0f;
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|UI")
	bool bShowRecordingControls = true;

	UFUNCTION(BlueprintCallable, Category="Telemetry")
	bool StartTelemetrySession();
	UFUNCTION(BlueprintCallable, Category="Telemetry")
	void PauseTelemetrySession();
	UFUNCTION(BlueprintCallable, Category="Telemetry")
	bool ResumeTelemetrySession();
	UFUNCTION(BlueprintCallable, Category="Telemetry")
	void ToggleTelemetryRecording();
	UFUNCTION(BlueprintPure, Category="Telemetry")
	bool IsTelemetrySessionPaused() const { return bSessionPaused; }
	UFUNCTION(BlueprintPure, Category="Telemetry")
	FText GetRecordingStatusText() const;
	UFUNCTION(BlueprintPure, Category="Telemetry")
	bool HasTelemetrySaveError() const { return bSaveError; }


	UFUNCTION(BlueprintCallable, Category="Telemetry")
	void StopTelemetrySession();

	UFUNCTION(BlueprintPure, Category="Telemetry")
	bool IsTelemetrySessionActive() const { return bSessionActive; }

	UFUNCTION(BlueprintPure, Category="Telemetry")
	FString GetTelemetryFilePath() const { return CsvFilePath; }

	UFUNCTION(BlueprintCallable, Category="Telemetry|Objective")
	void SetObjectiveLocation(const FVector& InObjectiveLocation);

	UFUNCTION(BlueprintCallable, Category="Telemetry|Objective")
	void SetObjectiveActor(AActor* InObjectiveActor);

	UFUNCTION(BlueprintCallable, Category="Telemetry|Objective")
	void SetCurrentObjective(const FString& InObjectiveId, const FString& InObjectiveName);

	UFUNCTION(BlueprintCallable, Category="Telemetry|Objective")
	void ClearObjective();

	UFUNCTION(BlueprintCallable, Category="Telemetry|Quest")
	void SetCurrentQuest(const FString& InQuestName, bool bInCompleted);

	UFUNCTION(BlueprintCallable, Category="Telemetry|Quest")
	void SetCurrentQuestCompleted(bool bInCompleted);

	UFUNCTION(BlueprintCallable, Category="Telemetry|Quest")
	void ClearCurrentQuest();

	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry|Controls")
	bool bEnableRecordingControls = true;
	/** Region remains empty until explicitly supplied by a level/BP; no fabricated NetworkTestRegion. */
	UFUNCTION(BlueprintCallable, Category="Telemetry")
	void SetRegionId(const FString& Id) { CurrentRegionId = Id; }
	UFUNCTION(BlueprintCallable, Category="Telemetry|Labels")
	bool ToggleLostRecording();
	UFUNCTION(BlueprintCallable, Category="Telemetry|Labels")
	bool SetLostRecording(bool bEnabled);
	UFUNCTION(BlueprintPure, Category="Telemetry|Labels")
	bool IsLostRecording() const { return bLostRecording; }
	UFUNCTION(BlueprintPure, Category="Telemetry|Labels")
	int32 GetLostSegmentId() const { return LostSegmentCounter; }
	UFUNCTION(BlueprintPure, Category="Telemetry")
	FString GetRecordingError() const { return RecordingError; }
	UFUNCTION(BlueprintPure, Category="Telemetry|Labels")
	FString GetLostTelemetryFilePath() const { return LostCsvFilePath; }
	/** Latest recorded CSV sample for the active network transport. This recorder never sends HTTP. */
	FString GetLatestTelemetryJson() const
	{
		return bSessionActive && RecordingWorld.Get() == GetWorld() ? LatestTelemetryJson : FString();
	}
	void RecordLabelEvent(const FString& Event, const FString& Reason = FString(), AQuestActor* ContextQuest = nullptr);

	/** Companion event CSV uses the same session clock; the existing 15-column sample CSV is unchanged. */
	void RecordQuestEvent(const FString& EventName, const FString& QuestId,
		const FString& QuestType, const FString& ObjectiveId, const FString& NPCId,
		const FString& TrackedQuestId, const FString& ActiveQuestIds, const FString& ActivityContext);

	/** Participant self-report only; independent from the model's lostness prediction. */
	UFUNCTION(BlueprintCallable, Category="Telemetry|SelfReport")
	void ToggleSelfReportedLost();
	UFUNCTION(BlueprintCallable, Category="Telemetry|SelfReport")
	void SetSelfReportedLost(bool bLost);
	UFUNCTION(BlueprintPure, Category="Telemetry|SelfReport")
	bool IsSelfReportedLost() const { return bSelfReportedLost; }
	FText GetSelfReportStatusText() const;

private:
	bool bSelfReportedLost = false;
	double LastSelfReportChangeSeconds = -1;
	void RecordSample();
	bool AppendBuffer(FString& Buffer, const FString& Path);
	bool FlushPendingRows();
	bool WriteSessionMetadata(const FString& Status);
	void RecordControlEvent(const FString& EventName, const FString& Context = TEXT("recording_control"));
	void UpdateRecordingControls();
	FVector ResolveObjectiveLocation(bool& bOutHasObjective) const;
	double ResolveNavigationDistance(const FVector& PlayerLocation, const FVector& GoalLocation, APawn* PlayerPawn);
	/** NavMesh path distance from the player to one actor. Returns -1 and sets OutStatus when the query fails. */
	double MeasureNavigationDistance(AActor* Target, const FVector& PlayerLocation, const FVector& GoalLocation, APawn* PlayerPawn,
		FString& OutStatus, FVector& OutGoal, bool& bOutHasGoal);
	void RefreshPoiNavigationDistances(const FVector& PlayerLocation, APawn* PlayerPawn);
	void InvalidateNavigationDistance();
	static FString EscapeCsv(const FString& Value);

	UPROPERTY(Transient)
	TObjectPtr<UTelemetryControlWidget> RecordingControls;
	TWeakObjectPtr<ATelemetryControlActor> ControlActor;
	TWeakObjectPtr<UWorld> RecordingWorld;
	FString LostCsvFilePath, LabelEventsFilePath, PendingLostRows, PendingLabelRows, RecordingError, CurrentRegionId;
	FString LatestTelemetryJson;
	FString CachedNavStatus = TEXT("no_objective");
	FVector CachedNavGoal = FVector::ZeroVector;
	bool bHasCachedNavGoal = false, bLostRecording = false;
	int32 LostSegmentCounter = 0;
	int64 NextSequence = 0;
	double NextAutoStartAttemptSeconds = 0;
	bool bSessionActive = false;
	bool bSessionPaused = false;
	bool bAutoStartSuppressed = false;
	bool bSaveError = false;
	FString MetadataFilePath;
	FString SessionId;
	FString SessionParticipantId;
	FString SessionScenarioId;
	FString SessionExperimentVersion;
	int32 SessionTrialNumber = 1;
	FString SessionStartedUtc;
	double LastFlushSeconds = 0.0;
	int64 SampleCount = 0;
	int64 QuestEventCount = 0;
	bool bHasObjectiveLocation = false;
	bool bHasPreviousPlayerLocation = false;
	float SampleAccumulator = 0.0f;
	double SessionStartSeconds = 0.0;
	double TotalDistanceCentimeters = 0.0;
	FVector ObjectiveLocation = FVector::ZeroVector;
	FVector PreviousPlayerLocation = FVector::ZeroVector;
	TWeakObjectPtr<AActor> ObjectiveActor;
	FString CurrentQuestName;
	FString CurrentObjectiveId;
	FString CurrentObjectiveName;
	bool bCurrentQuestCompleted = false;
	FString CsvFilePath;
	FString PendingRows;
	FString QuestEventsFilePath;
	FString PendingQuestEventRows;
	double CachedNavigationDistanceCm = -1.0;
	double LastNavigationQuerySeconds = 0.0;
	bool bNavigationQueryValid = false;
	/** Latest NavMesh distance per AQuestObjectiveActor POI (ObjectiveId -> cm). Refreshed at NavigationQueryRateHz. */
	TMap<FString, double> CachedPoiNavDistances;
	double LastPoiNavigationQuerySeconds = 0.0;
	bool bPoiNavigationValid = false;
};
