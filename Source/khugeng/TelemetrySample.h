#pragma once
#include "CoreMinimal.h"

/** One captured sample, shared by CSV and JSON. Labels are observations, never model predictions. */
struct FPlayerTelemetrySample
{
	FString Utc, SessionId, QuestId, QuestName, ObjectiveId, ObjectiveName, RegionId;
	FString ScenarioId, ScenarioCondition, ScenarioPhase, NavStatus = TEXT("no_objective");
	int64 Sequence = 0;
	int32 ScenarioStep = -1, LostSegment = 0;
	double Elapsed = 0, WorldElapsed = 0, StraightDistance = -1, NavDistance = -1, TotalDistance = 0, NavAge = -1;
	FVector Position = FVector::ZeroVector, Velocity = FVector::ZeroVector, NavGoal = FVector::ZeroVector;
	FRotator Camera = FRotator::ZeroRotator;
	/** POI ID -> NavMesh path distance (cm). Failed queries are omitted, never zero-filled. */
	TMap<FString, double> PoiNavDistances;
	bool bQuestCompleted = false, bSelfReportedLost = false, bHasNavGoal = false;
	static FString CsvHeader();
	FString ToCsvRow() const;
	FString ToJson() const;
};
