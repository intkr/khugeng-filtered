// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/StreetlightGraph.h"

#include "Components/SplineComponent.h"
#include "KD2Tree.h"

UStreetlightGraph::UStreetlightGraph()
{
    Locations = CreateDefaultSubobject<UKD2Tree>(TEXT("Locations"));
}

void UStreetlightGraph::Empty()
{
    AdjacencyMatrix.Empty();
}

bool UStreetlightGraph::IsEmpty() const
{
    return Locations->Num() == 0;
}

void UStreetlightGraph::ExtractSpawnpointLocations(const TArray<USplineComponent*>& Splines, const TArray<FVector>& Spawnpoints)
{
    UE_LOG(LogGuidance, Log, TEXT("%d splines, %d locations"), Splines.Num(), Spawnpoints.Num());

    Locations->Build(Spawnpoints);

    // O(Splines * Locations)
    // TODO: definitely optimizable with some culling but maybe later idk
    for (const auto* Spline : Splines)
    {
        BuildAdjacencyGraph(FindAdjacentLocationsFromSpline(Spline));
    }

#if WITH_EDITOR
    PrintExtractedLocationSummary();
#endif
}

TArray<int32> UStreetlightGraph::FindAdjacentLocationsFromSpline(const USplineComponent* Spline)
{
    TArray<int32> Indices;

    int32 SplinePoints = Spline->GetNumberOfSplinePoints();
    for (int32 SplineIndex = 0; SplineIndex < SplinePoints; SplineIndex++)
    {
        const FVector& SplinePoint = Spline->GetSplinePointAt(SplineIndex, ESplineCoordinateSpace::World).Position;
        // false positive, warning can be ignored
        auto [LocationIndex, DistSqr] = Locations->SearchNearest(SplinePoint);
        if (!IsCloseToSample(DistSqr))
        {
            continue;
        }

        Indices.Add(LocationIndex);
    }

    return Indices;
}

bool UStreetlightGraph::IsCloseToSample(double DistanceSqr) const
{
    const double DistanceCutoff = 200.0;
    const double Criteria = DistanceCutoff * DistanceCutoff;
    return DistanceSqr <= Criteria;
}

void UStreetlightGraph::BuildAdjacencyGraph(const TArray<int32>& AdjacentIndices)
{
    for (int32 Index = 0; Index < AdjacentIndices.Num() - 1; Index++)
    {
        const int32& PreviousIndex = AdjacentIndices[Index];
        const int32& NextIndex = AdjacentIndices[Index + 1];

        FAdjacencyArray& PreviousArray = AdjacencyMatrix.FindOrAdd(AdjacentIndices[Index]);
        FAdjacencyArray& NextArray = AdjacencyMatrix.FindOrAdd(AdjacentIndices[Index + 1]);

        PreviousArray.Indices.Add(NextIndex);
        NextArray.Indices.Add(PreviousIndex);
    }
}

TArray<FVector> UStreetlightGraph::GetSpawnpointCandidates(FVector Start, FVector End)
{
    int32 StartIndex = FindClosestLocationIndex(Start);
    int32 EndIndex = FindClosestLocationIndex(End);

    if (StartIndex == -1 || EndIndex == -1)
    {
        return TArray<FVector>();
    }

    TArray<int32> Path = GeneratePath(StartIndex, EndIndex);
    return ConvertToLocations(Path);
}

int32 UStreetlightGraph::FindClosestLocationIndex(FVector Target) const
{
    int32 BestIndex = -1;
    double BestDistance = TNumericLimits<double>::Max();
    for (int32 Index = 0; Index < Locations->Num(); Index++)
    {
        const FVector& Location = Locations->Get(Index);
        double Distance = FVector::Distance(Location, Target);

        if (Distance < BestDistance)
        {
            BestIndex = Index;
            BestDistance = Distance;
        }
    }

    return BestIndex;
}

TArray<int32> UStreetlightGraph::GeneratePath(int32 Start, int32 End)
{
    if (Start == End)
    {
        return TArray<int32>({ Start });
    }

    TArray<int32> Previous;
    TQueue<int32> Queue;
    int32 FinishMarker = -2;

    Previous.Init(-1, Locations->Num());
    Queue.Enqueue(Start);
    Previous[Start] = FinishMarker;

    int32 Current;
    while (Queue.Dequeue(Current))
    {
        const TArray<int32>& Adjacents = AdjacencyMatrix.FindOrAdd(Current).Indices;

        for (int32 Next : Adjacents)
        {
            if (Previous[Next] != -1)
            {
                continue;
            }

            Previous[Next] = Current;

            if (Next == End)
            {
                TArray<int32> Path;
                // note that this is reversed, which will be reversed again in 'ConvertToLocations()'
                for (int32 Node = End; Node != FinishMarker; Node = Previous[Node])
                {
                    Path.Add(Node);
                }
                return Path;
            }

            Queue.Enqueue(Next);
        }
    }

    // path doesn't exist
    return TArray<int32>();
}

TArray<FVector> UStreetlightGraph::ConvertToLocations(const TArray<int32>& Indices) const
{
    TArray<FVector> Array;

    // 'Indices', the path from 'Start' to 'End' is reversed by nature (see 'GeneratePath()'),
    // so the array is reversed back to correctly iterate from 'Start' to 'End'
    for (int32 Index : ReverseIterate(Indices))
    {
        Array.Add(Locations->Get(Index));
    }

    return Array;
}

#if WITH_EDITOR
void UStreetlightGraph::PrintExtractedLocationSummary() const
{
    int32 Vertices = AdjacencyMatrix.Num();
    int32 Edges = 0;
    for (const auto& [unused, Array] : AdjacencyMatrix)
    {
        Edges += Array.Indices.Num();
    }
    UE_LOG(LogGuidance, Log, TEXT("Adjacency matrix now contains %d vertices and %d edges."), Vertices, Edges);
}
#endif
