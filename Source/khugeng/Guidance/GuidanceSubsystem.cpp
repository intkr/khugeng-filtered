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

void UGuidanceSubsystem::ProvideGuidance(FVector Location, FVector Destination)
{
    //ProvideBirdGuidance();
    ProvideLightGuidance(Location, Destination);
}

void UGuidanceSubsystem::ProvideBirdGuidance(FVector Location, FVector Destination)
{
    // TODO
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
