// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "Components/SplineComponent.h"

#include "KD2Tree.h"
#include "GuidanceUtils.h"

#include "StreetlightGraph.generated.h"

USTRUCT()
struct FAdjacencyArray
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<int32> Indices;
};

USTRUCT()
struct FSplineData // TODO: think of a better name idk
{
	GENERATED_BODY()

	int32 LocationIndex = -1;
	float LocalDistance = TNumericLimits<float>::Max();
};

/**
 * 
 */
UCLASS()
class KHUGENG_API UStreetlightGraph : public UObject
{
	GENERATED_BODY()

public:
	UStreetlightGraph();

	void Empty();
	void ExtractSpawnpointLocations(const TArray<USplineComponent*>& Splines, const TArray<FVector>& Spawnpoints);
	TArray<FVector> GetSpawnpointCandidates(FVector Start, FVector End);
	bool IsEmpty() const { return Locations->Num() == 0; }

private:
	TArray<int32> FindAdjacentLocationsFromSpline(const USplineComponent* Spline);
	bool IsCloseToSample(double DistanceSqr) const;
	void BuildAdjacencyGraph(const TArray<int32>& AdjacentIndices);
#if WITH_EDITOR
	void PrintExtractedLocationSummary() const;
#endif

	int32 FindClosestLocationIndex(FVector Target) const;
	TArray<int32> GeneratePath(int32 Start, int32 End);
	TArray<FVector> ConvertToLocations(const TArray<int32>& Indices) const;

	UPROPERTY()
	TMap<int32, FAdjacencyArray> AdjacencyMatrix;

	UPROPERTY()
	TObjectPtr<UKD2Tree> Locations;
};
