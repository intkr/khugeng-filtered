// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"
#include "QuestScenarioTypes.h"
#include "QuestActor.generated.h"

class AQuestObjectiveActor;
class UQuestCompassWidget;

UENUM(BlueprintType)
enum class EQuestType : uint8
{
	Main UMETA(DisplayName="Main quest"),
	Side UMETA(DisplayName="Side quest")
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FQuestSimpleSignature);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FQuestObjectiveChangedSignature, AQuestObjectiveActor*, Objective);

/** Runs ordered or randomly selected objectives and updates player telemetry automatically. */
UCLASS(Blueprintable)
class KHUGENG_API AQuestActor : public AActor
{
	GENERATED_BODY()

public:
	AQuestActor();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	FName QuestId = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	FText QuestName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	EQuestType QuestType = EQuestType::Main;

	/** Assign level instances here. Used as the candidate pool when random selection is enabled. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Quest")
	TArray<TObjectPtr<AQuestObjectiveActor>> Objectives;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Scenario")
	bool bUseScenarioSteps = false;
	/** Ordered authored trials. When enabled, this replaces Objectives and random selection. */
	UPROPERTY(EditInstanceOnly, BlueprintReadOnly, Category="Quest|Scenario", meta=(EditCondition="bUseScenarioSteps"))
	TArray<FQuestScenarioStep> ScenarioSteps;
	UFUNCTION(BlueprintCallable, Category="Quest|Scenario")
	bool CompleteManualScenarioStep();
	UFUNCTION(BlueprintPure, Category="Quest|Scenario")
	FString GetCurrentScenarioId() const;
	UFUNCTION(BlueprintPure, Category="Quest|Scenario")
	FString GetCurrentScenarioCondition() const;
	UFUNCTION(BlueprintPure, Category="Quest|Scenario")
	FString GetCurrentScenarioPhase() const;
	TArray<AQuestObjectiveActor*> GetConfiguredObjectives() const;
	bool ValidateScenario(FText& Reason) const;

	/** Pick distinct objectives in random order each time a new quest starts. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Selection")
	bool bUseRandomObjectives = false;

	/** If fewer valid, distinct candidates exist, use all available candidates. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Selection", meta=(EditCondition="bUseRandomObjectives", ClampMin="1", UIMin="1"))
	int32 RandomObjectiveCount = 3;

	/** The visit order for this run. CurrentObjectiveIndex indexes this array. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Quest|Progress")
	TArray<TObjectPtr<AQuestObjectiveActor>> SelectedObjectives;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest")
	bool bAutoStart = false;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Quest|Progress")
	bool bIsTracked = false;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	bool bQuestActive = false;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	bool bQuestCompleted = false;

	UPROPERTY(BlueprintReadOnly, Category="Quest")
	int32 CurrentObjectiveIndex = INDEX_NONE;

	/** Map north as world yaw. 0 = +X, 90 = +Y. Shared with the camera compass. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Direction")
	float NorthYawDegrees = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Quest|Direction")
	bool bShowCompass = true;

	/** Captured once per objective; never tracks subsequent player movement. */
	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Quest|Direction")
	FText CurrentObjectiveDirection;

	/** Once per objective when a player position is available, including late spawning. */
	UPROPERTY(BlueprintAssignable, Category="Quest|Direction")
	FQuestSimpleSignature OnObjectiveDirectionReady;

	UFUNCTION(BlueprintPure, Category="Quest|Direction")
	FText GetCurrentObjectiveInstruction() const;

	/** Uses camera yaw, not the character mesh facing direction. */
	UFUNCTION(BlueprintPure, Category="Quest|Direction")
	FText GetPlayerFacingDirection() const;

	UPROPERTY(BlueprintAssignable, Category="Quest")
	FQuestSimpleSignature OnQuestStarted;

	UPROPERTY(BlueprintAssignable, Category="Quest")
	FQuestObjectiveChangedSignature OnObjectiveChanged;

	UPROPERTY(BlueprintAssignable, Category="Quest")
	FQuestSimpleSignature OnQuestCompleted;

	UFUNCTION(BlueprintCallable, Category="Quest")
	void StartQuest();

	UFUNCTION(BlueprintCallable, Category="Quest")
	void CompleteQuest();

	UFUNCTION(BlueprintCallable, Category="Quest")
	void ResetQuest();

	UFUNCTION(BlueprintPure, Category="Quest")
	AQuestObjectiveActor* GetCurrentObjective() const;

	void SetTrackingActive(bool bTracked);
	FString GetTelemetryQuestName() const;
	FString GetStableQuestId() const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION()
	void HandleObjectiveCompleted(AQuestObjectiveActor* CompletedObjective);

private:
	bool CaptureObjectiveDirection();
	void RetryObjectiveDirection();
	void EnsureCompass();
	FTimerHandle DirectionRetryTimer, ScenarioRouteTimer;
	int32 CurrentWaypointIndex = 0;
	bool bAwaitingScenarioDeparture = false;
	const FQuestScenarioStep* GetCurrentScenarioStep() const;
	void PollScenarioRoute();
	void EnableScenarioDestination();
	void RecordScenarioEvent(const FString& Event);

	UPROPERTY(Transient)
	TObjectPtr<UQuestCompassWidget> CompassWidget;
	void BuildObjectiveSequence();
	void ActivateCurrentObjective();
};
