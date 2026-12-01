// Copyright Epic Games, Inc. All Rights Reserved.

#include "QuestObjectiveActor.h"

#include "Components/SceneComponent.h"
#include "Components/ArrowComponent.h"
#include "Components/SphereComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/World.h"
#include "NavigationSystem.h"
#include "NavigationPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "HAL/PlatformTime.h"

namespace
{
	bool ProjectNavigationStart(UNavigationSystemV1* Nav, const ANavigationData* Data, APawn* Player,
		FNavLocation& Start, bool& bUsedGroundProjection)
	{
		bUsedGroundProjection = false;
		FNavLocation DefaultStart;
		const bool bHasDefault = Nav->ProjectPointToNavigation(Player->GetActorLocation(), DefaultStart, FVector(200,200,500), Data);
		// Overlapping floors can project a stair user onto terrain underneath.
		// Prefer the first physical, walkable surface below the feet. A bounded
		// downward trace also supports short jumps/drops beyond the usual 5m box.
		const FVector Feet = Player->GetNavAgentLocation();
		FHitResult Ground;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(TelemetryNavigationGround), false, Player);
		if (!Player->GetWorld()->LineTraceSingleByChannel(Ground, Feet, Feet - FVector(0,0,1000), ECC_Pawn, Params))
		{
			Start = DefaultStart;
			return bHasDefault;
		}
		// Keep the usual edge/step projection when it belongs to this surface.
		// A single ray can hit a steep stair riser/decal even while the capsule
		// stands on walkable NavMesh. Reject a different floor, not that normal.
		constexpr double SameSurfaceHeightToleranceCm = 150.0;
		if (bHasDefault && FMath::Abs(DefaultStart.Location.Z - Ground.ImpactPoint.Z) <= SameSurfaceHeightToleranceCm)
		{
			Start = DefaultStart;
			return true;
		}
		const ACharacter* Character = Cast<ACharacter>(Player);
		const UCharacterMovementComponent* Movement = Character ? Character->GetCharacterMovement() : nullptr;
		if (Movement ? !Movement->IsWalkable(Ground) : Ground.ImpactNormal.Z < .7f) return false;
		if (!Nav->ProjectPointToNavigation(Ground.ImpactPoint, Start, FVector(50,50,100), Data)) return false;
		// Keep the projected point on that surface, including NavMesh rasterization tolerance.
		if (FMath::Abs(Start.Location.Z - Ground.ImpactPoint.Z) > 100.0) return false;
		bUsedGroundProjection = !bHasDefault || !Start.Location.Equals(DefaultStart.Location, 1.0);
		return true;
	}
}

AQuestObjectiveActor::AQuestObjectiveActor()
{
	PrimaryActorTick.bCanEverTick = false;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);
	NavigationGoal = CreateDefaultSubobject<UArrowComponent>(TEXT("NavigationGoal"));
	NavigationGoal->SetupAttachment(SceneRoot);
	NavigationGoal->SetArrowColor(FLinearColor::Green);
	NavigationGoal->SetHiddenInGame(true);

	CompletionSphere = CreateDefaultSubobject<USphereComponent>(TEXT("CompletionSphere"));
	CompletionSphere->SetupAttachment(SceneRoot);
	CompletionSphere->InitSphereRadius(200.0f);
	CompletionSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CompletionSphere->SetCollisionResponseToAllChannels(ECR_Ignore);
	CompletionSphere->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
	CompletionSphere->SetGenerateOverlapEvents(true);
}

void AQuestObjectiveActor::BeginPlay()
{
	Super::BeginPlay();

	CompletionSphere->OnComponentBeginOverlap.AddDynamic(this, &AQuestObjectiveActor::HandleCompletionSphereOverlap);
}

void AQuestObjectiveActor::SetObjectiveActive(bool bNewActive)
{
	bIsActive = bNewActive && !bIsCompleted;
	CompletionSphere->SetCollisionEnabled(bIsActive ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
}

void AQuestObjectiveActor::CompleteObjective()
{
	if (!bIsActive || bIsCompleted)
	{
		return;
	}

	bIsCompleted = true;
	SetObjectiveActive(false);
	OnObjectiveCompleted.Broadcast(this);
}

void AQuestObjectiveActor::ResetObjective()
{
	bIsCompleted = false;
	SetObjectiveActive(false);
}

bool AQuestObjectiveActor::IsPlayerWithinCompletionRange(const APawn* Player) const
{
	if (!Player || !CompletionSphere) return false;
	const FVector Center = CompletionSphere->GetComponentLocation();
	const double Radius = CompletionSphere->GetScaledSphereRadius();
	if (const UCapsuleComponent* Capsule = Player->FindComponentByClass<UCapsuleComponent>())
	{
		const double HalfSegment = FMath::Max(0.0, static_cast<double>(Capsule->GetScaledCapsuleHalfHeight() - Capsule->GetScaledCapsuleRadius()));
		const FVector Offset = Capsule->GetUpVector() * HalfSegment;
		const FVector Closest = FMath::ClosestPointOnSegment(Center, Capsule->GetComponentLocation() - Offset, Capsule->GetComponentLocation() + Offset);
		return FVector::DistSquared(Center, Closest) <= FMath::Square(Radius + Capsule->GetScaledCapsuleRadius());
	}
	return CompletionSphere->IsOverlappingActor(Player) || FVector::DistSquared(Center, Player->GetActorLocation()) <= FMath::Square(Radius);
}

bool AQuestObjectiveActor::TrimPathToSphere(const TArray<FVector>& Points, const FVector& Center, double Radius, FVector& Entry, double& Distance)
{
	Distance = 0;
	if (Points.IsEmpty() || Radius < 0) return false;
	if (FVector::DistSquared(Points[0], Center) <= FMath::Square(Radius)) { Entry = Points[0]; return true; }
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		const FVector Delta = Points[Index] - Points[Index - 1];
		const FVector FromCenter = Points[Index - 1] - Center;
		const double A = Delta.SizeSquared();
		const double B = FVector::DotProduct(FromCenter, Delta);
		const double C = FromCenter.SizeSquared() - FMath::Square(Radius);
		const double Discriminant = B * B - A * C;
		if (A > UE_DOUBLE_SMALL_NUMBER && Discriminant >= 0)
		{
			const double T = (-B - FMath::Sqrt(Discriminant)) / A;
			if (T >= 0 && T <= 1)
			{
				Entry = Points[Index - 1] + Delta * T;
				Distance += Delta.Size() * T;
				return true;
			}
		}
		Distance += Delta.Size();
	}
	return false;
}

bool AQuestObjectiveActor::FindReachableNavigationGoal(APawn* Player, FVector& GoalLocation, double& PathDistanceCm, bool bForceRefresh) const
{
	GoalLocation = FVector::ZeroVector;
	PathDistanceCm = -1;
	if (!IsValid(Player) || !CompletionSphere || Player->GetWorld() != GetWorld())
	{ LastNavigationResolveTime = -1; CachedNavigationStatus = TEXT("invalid_context"); return false; }
	if (IsPlayerWithinCompletionRange(Player))
	{
		GoalLocation = Player->GetActorLocation();
		PathDistanceCm = 0;
		LastNavigationResolveTime = -1;
		CachedNavigationStatus = TEXT("valid");
		return true;
	}
	const FVector Center = CompletionSphere->GetComponentLocation();
	const double Radius = CompletionSphere->GetScaledSphereRadius();
	const double Now = FPlatformTime::Seconds();
	if (!bForceRefresh && CachedNavigationPlayer == Player && Center.Equals(CachedRangeCenter, .1)
		&& FMath::IsNearlyEqual(Radius, CachedRangeRadius, .1) && LastNavigationResolveTime >= 0 && Now - LastNavigationResolveTime < 1.0)
	{
		GoalLocation = CachedNavigationGoal;
		PathDistanceCm = CachedRangePathDistance;
		return PathDistanceCm >= 0;
	}
	CachedNavigationPlayer = Player;
	CachedRangeCenter = Center;
	CachedRangeRadius = Radius;
	LastNavigationResolveTime = Now;
	CachedRangePathDistance = -1;
	CachedNavigationStatus = TEXT("no_nav_data");
	UNavigationSystemV1* Nav = UNavigationSystemV1::GetCurrent(GetWorld());
	if (!Nav || Radius <= 0) return false;
	const ANavigationData* Data = Nav->GetNavDataForProps(Player->GetNavAgentPropertiesRef(), Player->GetActorLocation());
	if (!Data) return false;
	FNavLocation Start;
	bool bUsedGroundProjection = false;
	CachedNavigationStatus = TEXT("start_off_navmesh");
	if (!ProjectNavigationStart(Nav, Data, Player, Start, bUsedGroundProjection)) return false;
	CachedNavigationStatus = TEXT("no_complete_goal_path");
	const double InsetRadius = FMath::Max(0.0, Radius - 2.0);
	// Analytic sphere/ray intersection; a physics raycast cannot hit NavMesh polygons.
	const FVector Preferred = Center + (Start.Location - Center).GetSafeNormal() * InsetRadius;
	TArray<FVector> Candidates;
	auto AddCandidate = [&](const FVector& Point)
	{
		FNavLocation Confirmed;
		if (!Nav->ProjectPointToNavigation(Point, Confirmed, FVector(10,10,500), Data)) return;
		if (FVector::DistSquared(Confirmed.Location, Center) > FMath::Square(Radius)) return;
		if (!Candidates.ContainsByPredicate([&](const FVector& Existing) { return Existing.Equals(Confirmed.Location, 5.f); })) Candidates.Add(Confirmed.Location);
	};
	FNavLocation Projected;
	if (Nav->ProjectPointToNavigation(Preferred, Projected, FVector(100,100,Radius), Data)) AddCandidate(Projected.Location);
	// A radial projection alone can miss a road or select a disconnected bank.
	if (const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(Data))
	{
		TArray<FNavPoly> Polys;
		Recast->GetPolysInBox(FBox(Center - FVector(Radius), Center + FVector(Radius)), Polys);
		for (const FNavPoly& Poly : Polys)
		{
			FVector Inner, Outer;
			if (!Recast->GetClosestPointOnPoly(Poly.Ref, Center, Inner) || FVector::DistSquared(Inner, Center) > FMath::Square(Radius)) continue;
			AddCandidate(Inner);
			if (Recast->GetClosestPointOnPoly(Poly.Ref, Start.Location, Outer))
			{
				FVector Boundary; double Unused;
				if (TrimPathToSphere({Outer, Inner}, Center, InsetRadius, Boundary, Unused)) AddCandidate(Boundary);
			}
		}
	}
	Candidates.Sort([&](const FVector& A, const FVector& B) { return FVector::DistSquared(A, Start.Location) < FVector::DistSquared(B, Start.Location); });
	for (const FVector& Candidate : Candidates)
	{
		const UNavigationPath* Path = Nav->FindPathToLocationSynchronously(GetWorld(), Start.Location, Candidate, Player);
		if (!Path || !Path->IsValid() || Path->IsPartial()) continue;
		GoalLocation = Candidate;
		PathDistanceCm = Path->GetPathLength();
		FVector Entry; double EntryDistance;
		if (TrimPathToSphere(Path->PathPoints, Center, InsetRadius, Entry, EntryDistance))
		{
			FNavLocation OnNav;
			// Off-mesh links may cross the sphere in the air: require a real NavMesh point.
			if (Nav->ProjectPointToNavigation(Entry, OnNav, FVector(5,5,10), Data)
				&& FVector::DistSquared(OnNav.Location, Center) <= FMath::Square(Radius))
			{
				const UNavigationPath* EntryPath = Nav->FindPathToLocationSynchronously(GetWorld(), Start.Location, OnNav.Location, Player);
				if (EntryPath && EntryPath->IsValid() && !EntryPath->IsPartial())
				{
					GoalLocation = OnNav.Location;
					PathDistanceCm = EntryPath->GetPathLength();
				}
			}
		}
		CachedNavigationGoal = GoalLocation;
		CachedRangePathDistance = PathDistanceCm;
		CachedNavigationStatus = bUsedGroundProjection ? TEXT("valid_ground_projection") : TEXT("valid");
		return true;
	}
	return false;
}

void AQuestObjectiveActor::HandleCompletionSphereOverlap(
	UPrimitiveComponent* OverlappedComponent,
	AActor* OtherActor,
	UPrimitiveComponent* OtherComponent,
	int32 OtherBodyIndex,
	bool bFromSweep,
	const FHitResult& SweepResult)
{
	if (!bCompleteOnPlayerOverlap || !bIsActive || !OtherActor)
	{
		return;
	}

	if (OtherActor == UGameplayStatics::GetPlayerPawn(this, 0))
	{
		CompleteObjective();
	}
}

FVector AQuestObjectiveActor::GetNavigationGoalLocation() const
{
	return bUseNavigationGoal && NavigationGoal ? NavigationGoal->GetComponentLocation() : GetActorLocation();
}
