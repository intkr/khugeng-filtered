// Copyright Epic Games, Inc. All Rights Reserved.

#include "QuestObjectiveActor.h"

#include "Components/SceneComponent.h"
#include "Components/ArrowComponent.h"
#include "Components/SphereComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/Pawn.h"
#include "NavigationSystem.h"
#include "NavigationPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "HAL/PlatformTime.h"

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
	if (!IsValid(Player) || !CompletionSphere || Player->GetWorld() != GetWorld()) return false;
	if (IsPlayerWithinCompletionRange(Player))
	{
		GoalLocation = Player->GetActorLocation();
		PathDistanceCm = 0;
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
	UNavigationSystemV1* Nav = UNavigationSystemV1::GetCurrent(GetWorld());
	if (!Nav || Radius <= 0) return false;
	const ANavigationData* Data = Nav->GetNavDataForProps(Player->GetNavAgentPropertiesRef(), Player->GetActorLocation());
	if (!Data) return false;
	FNavLocation Start;
	if (!Nav->ProjectPointToNavigation(Player->GetActorLocation(), Start, FVector(200,200,500), Data)) return false;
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
