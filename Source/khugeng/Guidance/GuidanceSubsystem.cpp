// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/GuidanceSubsystem.h"

DEFINE_LOG_CATEGORY(LogGuidance);

UGuidanceSubsystem::UGuidanceSubsystem()
{
    StreetlightGraph = CreateDefaultSubobject<UStreetlightGraph>(TEXT("StreetlightGraph"));
}

void UGuidanceSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
}

void UGuidanceSubsystem::LoadStreetlightSpawnpoints(const TArray<USplineComponent*>& Splines, const TArray<FVector>& Locations)
{
    StreetlightGraph->ExtractSpawnpointLocations(Splines, Locations);
}

void UGuidanceSubsystem::LoadBirdGuidanceClasses(const TArray<TSubclassOf<ALinearMovementGuidance>>& BirdTypes)
{
    BirdClasses.Append(BirdTypes);
    UE_LOG(LogGuidance, Log, TEXT("Assigned %d class types for birds."), BirdClasses.Num());
}

void UGuidanceSubsystem::ProvideGuidance(FVector Location, FVector Destination)
{
    ProvideBirdGuidance(Location, Destination, FLinearMovementGuidanceParameters());
    ProvideLightGuidance(Location, Destination);
}

void UGuidanceSubsystem::ProvideBirdGuidance(FVector Location, FVector Destination, FLinearMovementGuidanceParameters Parameters)
{
    if (BirdClasses.IsEmpty())
    {
        return;
    }
    
    const auto& Class = BirdClasses[FMath::RandRange(0, BirdClasses.Num() - 1)];

    FVector Direction = Destination - Location;
    Direction.Z = 0.0;
    FRotator Rotation = Direction.GetSafeNormal().Rotation();

    FVector SpawnLocation = Location;
    SpawnLocation.Z = FMath::RandRange(Parameters.HeightRange.X, Parameters.HeightRange.Y);
    FActorSpawnParameters SpawnParameters;
    ALinearMovementGuidance* Bird = GetWorld()->SpawnActor<ALinearMovementGuidance>(Class, SpawnLocation, Rotation, SpawnParameters);

    float MinimumBirdLifeTime = 1.0f;
    float BirdLifetime = FMath::Max((float)(Direction.Length() / Parameters.Speed), MinimumBirdLifeTime);
    Bird->InitializeGuide(BirdLifetime, Parameters);
}

void UGuidanceSubsystem::ProvideLightGuidance(FVector Location, FVector Destination, FVector Offset)
{
    if (StreetlightGraph->IsEmpty())
    {
        UE_LOG(LogGuidance, Log, TEXT("No available position candidates found, failed to provide streetlight guidance."));
        return;
    }

    TArray<FVector> Candidates = StreetlightGraph->GetSpawnpointCandidates(Location, Destination);
    SpawnStreetlights(Candidates, Offset);
}

void UGuidanceSubsystem::SpawnStreetlights(TArray<FVector>& SpawnLocations, FVector Offset) const
{
    UE_LOG(LogGuidance, Log, TEXT("Filtered %d locations."), SpawnLocations.Num());
    FActorSpawnParameters Parameters;
    FRotator Rotation = FRotator();

    AStreetlightGuidance* Streetlight;
    int32 Count = std::min(SpawnLocations.Num(), MaxLightsPerRequest);
    for (int32 Index = 0; Index < Count; Index++)
    {
        FVector Location = SpawnLocations[Index] + Offset;
        Streetlight = GetWorld()->SpawnActor<AStreetlightGuidance>(AStreetlightGuidance::StaticClass(), Location, Rotation, Parameters);
        if (Streetlight)
        {
            Streetlight->InitializeLight(LightLifetime, LightAnimationDelay * (float)Index);
        }
    }
}
