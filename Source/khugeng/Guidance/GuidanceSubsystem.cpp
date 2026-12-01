// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/GuidanceSubsystem.h"

#include "NavigationSystem.h"
#include "AIController.h"

#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Components/SplineComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "GuidanceResponse/GuidanceTelemetryTypes.h"

#include "GuidanceUtils.h"
#include "StreetlightGuidance.h"
#include "StreetlightGraph.h"
#include "LinearMovementGuidance.h"

#include "QuestActor.h"
#include "QuestObjectiveActor.h"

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

void UGuidanceSubsystem::LoadGuidanceClasses(const TArray<TSubclassOf<ALinearMovementGuidance>>& BirdTypes, const TArray<TSubclassOf<ACharacter>>& NPCTypes)
{
    BirdClasses.Append(BirdTypes);
    UE_LOG(LogGuidance, Log, TEXT("Assigned %d class types for birds."), BirdClasses.Num());

    NPCClasses.Append(NPCTypes);
    UE_LOG(LogGuidance, Log, TEXT("Assigned %d class types for NPCs."), NPCClasses.Num());
}

void UGuidanceSubsystem::ConnectToQuestActor(AQuestActor* Actor)
{
    // Null explicitly disconnects guidance during free exploration.
    QuestActor = Actor;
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

    FVector Offset = Destination - Location;
    Offset.Z = 0.0;

    double Distance = Offset.Length();
    FVector Direction = Offset.GetSafeNormal(1e-8, FVector::ForwardVector);

    FVector SpawnLocation = GetSpawnCandidate(Location, Direction);
    SpawnLocation.Z = FMath::RandRange(Parameters.HeightRange.X, Parameters.HeightRange.Y);

    FActorSpawnParameters SpawnParameters;
    FRotator Rotation = Direction.Rotation();
    ALinearMovementGuidance* Bird = GetWorld()->SpawnActor<ALinearMovementGuidance>(Class, SpawnLocation, Rotation, SpawnParameters);

    float MinimumBirdLifeTime = 1.0f;
    float BirdLifetime = FMath::Max((float)(Distance / Parameters.Speed), MinimumBirdLifeTime);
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

void UGuidanceSubsystem::ProvideNPCGuidance(FVector Location, FVector Destination, double DestinationRadius)
{
    UWorld* World = GetWorld();

    if (!World || NPCClasses.IsEmpty())
    {
        return;
    }

    TSubclassOf<ACharacter> NPC = NPCClasses[FMath::RandRange(0, NPCClasses.Num() - 1)];
    FVector Forward = (Destination - Location).GetSafeNormal2D(1e-8, FVector::ForwardVector);
    FVector Candidate = GetSpawnCandidate(Location, Forward);

    Candidate = ProjectToNavMesh(Candidate, SearchDistance);
    // some offset to reduce chance of collision
    Candidate += GetHalfHeight(NPC);
    
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
    const FRotator Rotation = Forward.Rotation();
    ACharacter* Actor = World->SpawnActor<ACharacter>(NPC, Candidate, Rotation, Params);

    if (!Actor)
    {
        UE_LOG(LogGuidance, Log, TEXT("Actor failed to spawn."));
        return;
    }

    Destination = ProjectToNavMesh(Destination, DestinationRadius);
    OrderActorToMove(Actor, Destination, DestinationRadius);
}

bool UGuidanceSubsystem::IsObjectiveWithinProximity(FVector Location, float ObjectiveRadiusMultiplier) const
{
    if (!IsValid(QuestActor) || !IsValid(QuestActor->GetCurrentObjective()))
    {
        return false;
    }

    // Proximity still refers to the authored volume, not its moving entry point.
    const AQuestObjectiveActor* Objective = QuestActor->GetCurrentObjective();
    FVector Destination = Objective->CompletionSphere ? Objective->CompletionSphere->GetComponentLocation() : Objective->GetActorLocation();
    float ProximityRadius = GetObjectiveRadius();
    return FVector::Distance(Location, Destination) <= ProximityRadius * ObjectiveRadiusMultiplier;
}

FVector UGuidanceSubsystem::GetObjectiveLocation() const
{
    if (!IsValid(QuestActor))
    {
        return FVector();
    }

    AQuestObjectiveActor* Objective = QuestActor->GetCurrentObjective();
    if (!IsValid(Objective)) return FVector::ZeroVector;
    const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    FVector Goal; double Distance;
    if (Objective->FindReachableNavigationGoal(Controller ? Controller->GetPawn() : nullptr, Goal, Distance)) return Goal;
    return Objective->GetActorLocation();
}

float UGuidanceSubsystem::GetObjectiveRadius() const
{
    if (!IsValid(QuestActor))
    {
        return 0.0f;
    }

    AQuestObjectiveActor* Objective = QuestActor->GetCurrentObjective();
    return IsValid(Objective) && Objective->CompletionSphere ? Objective->CompletionSphere->GetScaledSphereRadius() : 0.0f;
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

FVector UGuidanceSubsystem::GetSpawnCandidate(FVector Location, FVector Forward) const
{
    FVector SearchCenter = Location - Forward * SearchDistance;

    const double Angle = FMath::FRand() * 2.0 * PI;
    const double OffsetDistance = FMath::FRand() * SearchDistance;
    FVector SearchOffset = FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * OffsetDistance;
    return SearchCenter + SearchOffset;
}

FVector UGuidanceSubsystem::ProjectToNavMesh(FVector Location, double Radius) const
{
    UWorld* World = GetWorld();
    UNavigationSystemV1* NavSys = UNavigationSystemV1::GetCurrent(World);
    if (!NavSys)
    {
        UE_LOG(LogTemp, Warning, TEXT("No navigation system found."));
        return Location;
    }

    ANavigationData* NavData = NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate);
    if (!NavData)
    {
        UE_LOG(LogTemp, Warning, TEXT("No NavData found."));
        return Location;
    }

    FNavLocation NavLocation;
    FVector Extent(Radius, Radius, 500.0); // Z is a fixed value to prevent spawning below ground or above buildings
    bool bFound = false;
    bFound = NavSys->ProjectPointToNavigation(Location, NavLocation, Extent, NavData, nullptr);

    if (!bFound)
    {
        UE_LOG(LogTemp, Warning, TEXT("No valid position found."));
        return Location;
    }

    return NavLocation.Location;
}

FVector UGuidanceSubsystem::GetHalfHeight(TSubclassOf<ACharacter> Character) const
{
    float HalfHeight = Character->GetDefaultObject<ACharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    return FVector(0.0f, 0.0f, HalfHeight);
}

void UGuidanceSubsystem::OrderActorToMove(ACharacter* Actor, FVector Destination, double Radius)
{
    AAIController* Controller = Cast<AAIController>(Actor->GetController());
    if (!Controller)
    {
        UE_LOG(LogGuidance, Log, TEXT("Unable to find controller"));
        return;
    }

    Controller->MoveToLocation(Destination, Radius);
}

FVector UGuidanceSubsystem::GetPlayerLocation() const
{
    const UWorld* World = GetWorld();
    const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
    const APawn* Pawn = Controller && Controller->IsLocalController() ? Controller->GetPawn() : nullptr;
    return IsValid(Pawn) ? Pawn->GetActorLocation() : FVector::ZeroVector;
}

void UGuidanceSubsystem::HandleGuideResponse(const FGuidanceTickResponse& Response)
{
    if (!CanHandleResponse(Response))
    {
        return;
    }

    // Restore the existing network response -> NPC guidance integration.
    ProvideNPCGuidance(GetPlayerLocation(), GetObjectiveLocation(), 50.0);
    UpdateLastGuideTime();
}

bool UGuidanceSubsystem::CanHandleResponse(const FGuidanceTickResponse& Response)
{
    const UWorld* World = GetWorld();
    const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
    APawn* Pawn = Controller && Controller->IsLocalController() ? Controller->GetPawn() : nullptr;
    // During free exploration or after completion there is no destination to guide toward.
    if (!World || !IsValid(Pawn) || !IsValid(QuestActor) || !QuestActor->bQuestActive
        || !IsValid(QuestActor->GetCurrentObjective()))
    {
        return false;
    }
    if (Response.Lostness.LostScore < 0.6)
    {
        return false;
    }
    FVector Goal; double Distance;
    if (!QuestActor->GetCurrentObjective()->FindReachableNavigationGoal(Pawn, Goal, Distance) || Distance <= 0) return false;
    return World->GetTimeSeconds() - LastGuideTime >= MinimumGuideInterval;
}

void UGuidanceSubsystem::UpdateLastGuideTime()
{
    LastGuideTime = GetWorld()->GetTimeSeconds();
}
