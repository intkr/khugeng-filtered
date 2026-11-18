// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/GuidanceSubsystem.h"

#include "NavigationSystem.h"
#include "AIController.h"
#include "Kismet/GameplayStatics.h"

#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Components/SplineComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"

#include "GuidanceUtils.h"
#include "StreetlightGuidance.h"
#include "StreetlightGraph.h"
#include "LinearMovementGuidance.h"

#include "QuestActor.h"
#include "QuestObjectiveActor.h"

#include "GuidanceNetworkHandler.h"

DEFINE_LOG_CATEGORY(LogGuidance);

void UGuidanceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    StreetlightGraph = NewObject<UStreetlightGraph>(this);
    NetworkHandler = NewObject<UGuidanceNetworkHandler>(this);

    NetworkHandler->GuianceResponseReceived.AddDynamic(this, &UGuidanceSubsystem::HandleGuideResponse);
}

void UGuidanceSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    
    InitializePythonServer();

    // absolutely arbitrary with no baseline idk
    SetGuidanceAttributes(EGuidanceType::Streetlight, FGuidanceAttributes(0.6, 15000));
    SetGuidanceAttributes(EGuidanceType::Bird, FGuidanceAttributes(0.3, 20000));
    SetGuidanceAttributes(EGuidanceType::NPC, FGuidanceAttributes(0.5, 8000));
}

void UGuidanceSubsystem::InitializePythonServer()
{
    MessageNumber = 0;

    NetworkHandler->StartServer();

    FTimerManager& TimerManager = GetWorld()->GetTimerManager();
    TimerManager.SetTimer(
        SampleHandle,
        this,
        &UGuidanceSubsystem::SendSampleToPythonServer,
        1.0f / SampleFrequency,
        true
    );
}

void UGuidanceSubsystem::Deinitialize()
{
    Super::Deinitialize();

    NetworkHandler->StopServer();

    FTimerManager& TimerManager = GetWorld()->GetTimerManager();
    TimerManager.ClearTimer(SampleHandle);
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

void UGuidanceSubsystem::SetStreetlightParameters(FStreetlightGuidanceParameters Parameters, FStreetlightGuidanceMetaParameters MetaParameters)
{
    LightParameters = Parameters;
    LightMetaParameters = MetaParameters;
}

void UGuidanceSubsystem::SetGuidanceAttributes(EGuidanceType Type, FGuidanceAttributes Attribute)
{
    Attributes.Emplace(Type, Attribute);
}

void UGuidanceSubsystem::ProvideGuidance(FVector Location, FVector Destination, EGuidanceType Type)
{
    switch (Type)
    {
    case EGuidanceType::Streetlight:
        ProvideLightGuidance(Location, Destination);
        break;
    case EGuidanceType::Bird:
        ProvideBirdGuidance(Location, Destination, FLinearMovementGuidanceParameters());
        break;
    case EGuidanceType::NPC:
        ProvideNPCGuidance(Location, Destination, GetObjectiveRadius());
        break;
    }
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

bool UGuidanceSubsystem::IsObjectiveValid() const
{
    return IsValid(QuestActor) && IsValid(QuestActor->GetCurrentObjective());
}

bool UGuidanceSubsystem::IsObjectiveWithinProximity(FVector Location, float ObjectiveRadiusMultiplier) const
{
    if (!IsObjectiveValid())
    {
        return false;
    }

    FVector Destination = GetObjectiveLocation();
    float ProximityRadius = GetObjectiveRadius();
    return FVector::Distance(Location, Destination) <= ProximityRadius * ObjectiveRadiusMultiplier;
}

FVector UGuidanceSubsystem::GetObjectiveLocation() const
{
    if (!IsObjectiveValid())
    {
        return FVector();
    }

    return QuestActor->GetCurrentObjective()->GetActorLocation();
}

float UGuidanceSubsystem::GetObjectiveRadius() const
{
    if (!IsObjectiveValid() || !IsValid(QuestActor->GetCurrentObjective()->CompletionSphere))
    {
        return 0.0f;
    }

    return QuestActor->GetCurrentObjective()->CompletionSphere->GetScaledSphereRadius();
}

void UGuidanceSubsystem::SpawnStreetlights(TArray<FVector>& SpawnLocations, FVector Offset) const
{
    UE_LOG(LogGuidance, Log, TEXT("Filtered %d locations."), SpawnLocations.Num());
    FActorSpawnParameters Parameters;
    FRotator Rotation = FRotator();

    AStreetlightGuidance* Streetlight;
    int32 Count = SpawnLocations.Num();
    if (LightMetaParameters.LimitLightsPerRequest)
    {
        Count = std::min(SpawnLocations.Num(), LightMetaParameters.MaxLightsPerRequest);
    }
    for (int32 Index = 0; Index < Count; Index++)
    {
        FVector Location = SpawnLocations[Index] + Offset;
        Streetlight = GetWorld()->SpawnActor<AStreetlightGuidance>(AStreetlightGuidance::StaticClass(), Location, Rotation, Parameters);
        if (Streetlight)
        {
            Streetlight->InitializeLight(LightMetaParameters.GuideLifetime, LightMetaParameters.AnimationDelay * (float)Index);
            Streetlight->InitializeLightParameters(LightParameters);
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

void UGuidanceSubsystem::StartPythonServer()
{
    if (!GetWorld())
    {
        return;
    }

    NetworkHandler->StartServer();
}

void UGuidanceSubsystem::StopPythonServer()
{
    NetworkHandler->StopServer();
}

void UGuidanceSubsystem::SendSampleToPythonServer()
{
    if (!NetworkHandler->IsServerValid() || !GetWorld())
    {
        return;
    }

    NetworkHandler->PostToServer(GeneratePostContent());
}

FString UGuidanceSubsystem::GeneratePostContent()
{
    UWorld* World = GetWorld();
    APawn* Player = UGameplayStatics::GetPlayerPawn(World, 0);
    APlayerController* PlayerController = UGameplayStatics::GetPlayerController(World, 0);

    if (!Player || !PlayerController)
    {
        return FString();
    }

    MessageNumber++;
    FVector Position = Player->GetActorLocation();
    FVector Velocity = Player->GetVelocity();
    FRotator Rotation = Player->GetViewRotation();
    double Distance = (GetObjectiveLocation() - Position).Length();

    return FString::Printf(
        TEXT("{\"session_id\":\"%s\",\"sequence\":%d,\"timestamp\":%.6f,")
        TEXT("\"position\":{\"x\":%.6f,\"y\":%.6f,\"z\":%.6f},")
        TEXT("\"velocity_cm_s\":{\"x\":%.6f,\"y\":%.6f,\"z\":%.6f},")
        TEXT("\"camera_yaw\":%.6f,\"camera_pitch\":%.6f,")
        TEXT("\"region_id\":\"NetworkTestRegion\",\"poi_nav_distance_cm\":{\"%s\":%.6f}}"),
        TEXT(""), MessageNumber, World->GetTimeSeconds(),
        Position.X, Position.Y, Position.Z,
        Velocity.X, Velocity.Y, Velocity.Z,
        Rotation.Yaw, Rotation.Pitch,
        *GetObjectiveID(), Distance
    );
}

FString UGuidanceSubsystem::GetObjectiveID()
{
    if (!IsObjectiveValid())
    {
        return FString();
    }

    return QuestActor->GetCurrentObjective()->ObjectiveId.ToString();
}

FVector UGuidanceSubsystem::GetPlayerLocation() const
{
    const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    const APawn* Pawn = Controller && Controller->IsLocalController() ? Controller->GetPawn() : nullptr;
    if (!Pawn)
    {
        UE_LOG(LogGuidance, Warning, TEXT("Player pawn not found"));
        return FVector();
    }

    return Pawn->GetActorLocation();
}

void UGuidanceSubsystem::HandleGuideResponse(const FGuidanceTickResponse& Response)
{
    if (!CanHandleResponse(Response))
    {
        return;
    }

    ProvideGuidance(GetPlayerLocation(), GetObjectiveLocation(), ChooseType(Response));
    UpdateLastGuideTime();
}

bool UGuidanceSubsystem::CanHandleResponse(const FGuidanceTickResponse& Response)
{
    if (!Response.Lostness.bIsLost)
    {
        return false;
    }

    double Time = GetWorld()->GetTimeSeconds();
    if (Time - LastGuideTime < MinimumGuideInterval)
    {
        return false;
    }

    return true;
}

EGuidanceType UGuidanceSubsystem::ChooseType(const FGuidanceTickResponse& Response)
{
    TArray<TPair<EGuidanceType, double>> Weights;

    double Distance = (GetObjectiveLocation() - GetPlayerLocation()).Length();
    double Score = Response.Lostness.LostScore;
    double Sum = 0.0;
    for (const auto& [Type, Attribute] : Attributes)
    {
        // best match will have lowest weight here
        double Weight = FMath::Loge(FMath::Abs(Distance - Attribute.IdealDistance) + 1.0) * FMath::Abs(Score - Attribute.IdealLostScore);
        Weights.Emplace(Type, Weight);

        Sum += Weight;
    }

    // normalize and make the best match have the largest weight
    for (auto& [Type, Weight] : Weights)
    {
        Weight = 1.0 - Weight / Sum;
    }

    double RandomValue = double(FMath::FRand());
    int32 Index = 0;
    for (int32 i = 0; i < Weights.Num() - 1; i++)
    {
        RandomValue -= Weights[i].Value;

        if (RandomValue <= 0.0)
        {
            break;
        }
    }

    return Weights[Index].Key;
}

void UGuidanceSubsystem::UpdateLastGuideTime()
{
    LastGuideTime = GetWorld()->GetTimeSeconds();
}