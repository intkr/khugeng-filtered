// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "PlayerTelemetrySubsystem.generated.h"

class AActor;
class APawn;
class ATelemetryControlActor;
class AQuestActor;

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

	UFUNCTION(BlueprintCallable, Category="Telemetry")
	bool StartTelemetrySession();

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
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category="Telemetry", meta=(ClampMin="1.0"))
	float FlushIntervalSeconds = 5.f;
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

	/** Companion event CSV uses the same session clock. */
	void RecordQuestEvent(const FString& EventName, const FString& QuestId,
		const FString& QuestType, const FString& ObjectiveId, const FString& NPCId,
		const FString& TrackedQuestId, const FString& ActiveQuestIds, const FString& ActivityContext);

private:
	void RecordSample();
	bool AppendBuffer(FString& Buffer, const FString& Path);
	void FlushPendingRows();
	FVector ResolveObjectiveLocation(bool& bOutHasObjective) const;
	double ResolveNavigationDistance(const FVector& PlayerLocation, const FVector& GoalLocation, APawn* PlayerPawn);
	void InvalidateNavigationDistance();
	static FString EscapeCsv(const FString& Value);

	TWeakObjectPtr<ATelemetryControlActor> ControlActor;
	TWeakObjectPtr<UWorld> RecordingWorld;
	FString SessionId, LostCsvFilePath, LabelEventsFilePath, PendingLostRows, PendingLabelRows, RecordingError, CurrentRegionId;
	FString LatestTelemetryJson;
	FString CachedNavStatus = TEXT("no_objective");
	FVector CachedNavGoal = FVector::ZeroVector;
	bool bHasCachedNavGoal = false, bLostRecording = false;
	int32 LostSegmentCounter = 0;
	int64 NextSequence = 0;
	double LastFlushSeconds = 0;
	double NextAutoStartAttemptSeconds = 0;
	bool bSessionActive = false;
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
};
