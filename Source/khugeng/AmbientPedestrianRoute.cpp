#include "AmbientPedestrianRoute.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

AAmbientPedestrianRoute::AAmbientPedestrianRoute()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.5f;
	Route = CreateDefaultSubobject<USplineComponent>(TEXT("Route"));
	SetRootComponent(Route);
	Route->ClearSplinePoints(false);
	Route->AddSplinePoint(FVector(0, 0, 0), ESplineCoordinateSpace::Local, false);
	Route->AddSplinePoint(FVector(1000, 0, 0), ESplineCoordinateSpace::Local, false);
	Route->AddSplinePoint(FVector(1000, 1000, 0), ESplineCoordinateSpace::Local, false);
	Route->AddSplinePoint(FVector(0, 1000, 0), ESplineCoordinateSpace::Local, false);
	Route->SetClosedLoop(true);
}

void AAmbientPedestrianRoute::BeginPlay()
{
	Super::BeginPlay();
	if (!PersonMesh || !MovementAnimation || !PersonMesh->GetSkeleton()
		|| PersonMesh->GetSkeleton() != MovementAnimation->GetSkeleton()
		|| Route->GetSplineLength() < 1.f)
	{
		UE_LOG(LogTemp, Warning, TEXT("%s: assign a mesh, movement animation using the same skeleton, and nonzero route."), *GetName());
		SetActorTickEnabled(false);
		return;
	}
	FRandomStream Random(RandomSeed);
	const int32 Count = FMath::Clamp(PersonCount, 1, 20);
	StartTime = GetWorld()->GetTimeSeconds();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		USkeletalMeshComponent* Person = NewObject<USkeletalMeshComponent>(this);
		Person->SetupAttachment(Route);
		Person->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Person->SetGenerateOverlapEvents(false);
		Person->SetCanEverAffectNavigation(false);
		Person->SetCastShadow(bCastShadows);
		Person->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
		Person->bEnableUpdateRateOptimizations = true;
		Person->SetSkeletalMesh(PersonMesh);
		Person->RegisterComponent();
		Person->SetWorldScale3D(FVector(FMath::Max(PersonScale, 0.01f)));
		const float ActualSpeed = FMath::Max(Speed, 1.f) * Random.FRandRange(
			1.f - FMath::Clamp(SpeedVariation, 0.f, 0.3f), 1.f + FMath::Clamp(SpeedVariation, 0.f, 0.3f));
		Person->PlayAnimation(MovementAnimation, true);
		Person->SetPlayRate(ActualSpeed / FMath::Max(AnimationReferenceSpeed, 1.f));
		Person->SetPosition(Random.FRand() * MovementAnimation->GetPlayLength(), false);
		People.Add(Person);
		StartDistances.Add(Route->GetSplineLength() * (Index + Random.FRandRange(0.f, 0.3f)) / Count);
		Speeds.Add(ActualSpeed);
	}
	UpdatePeople();
}

void AAmbientPedestrianRoute::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdatePeople();
}

void AAmbientPedestrianRoute::UpdatePeople()
{
	const double Length = Route->GetSplineLength();
	if (Length < 1.0) return;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	FVector ViewLocation = FVector::ZeroVector;
	FRotator ViewRotation;
	if (PC) PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
	const double Elapsed = GetWorld()->GetTimeSeconds() - StartTime;
	const float Near = FMath::Max(NearDistance, 100.f);
	const float Far = FMath::Max(HideDistance, Near + 100.f);
	float NextInterval = 0.5f;
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		// Absolute elapsed time preserves travel speed when updates are throttled or hidden.
		double Travel = StartDistances[Index] + Elapsed * Speeds[Index] * (bReverseDirection ? -1.0 : 1.0);
		const double Period = Route->IsClosedLoop() ? Length : Length * 2.0;
		Travel = FMath::Fmod(Travel, Period);
		if (Travel < 0.0) Travel += Period;
		const bool bReturning = !Route->IsClosedLoop() && Travel > Length;
		const float Distance = static_cast<float>(bReturning ? Period - Travel : Travel);
		FVector Location = Route->GetLocationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
		FRotator Heading = Route->GetRotationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
		Heading.Pitch = 0.f;
		Heading.Roll = 0.f;
		if (bReturning != bReverseDirection) Heading.Yaw += 180.f;
		Location += Heading.RotateVector(MeshOffset);
		const float DistanceSquared = FVector::DistSquared(ViewLocation, Location);
		const bool bVisible = PC && DistanceSquared <= FMath::Square(Far);
		const bool bNear = bVisible && DistanceSquared <= FMath::Square(Near);
		USkeletalMeshComponent* Person = People[Index];
		Person->SetComponentTickEnabled(bVisible);
		if (bVisible)
		{
			Person->SetWorldLocationAndRotation(Location, Heading.Quaternion() * MeshRotationOffset.Quaternion());
			Person->SetComponentTickInterval(bNear ? 0.f : 0.1f);
			NextInterval = FMath::Min(NextInterval, bNear ? 0.f : 0.1f);
		}
		Person->SetVisibility(bVisible);
	}
	SetActorTickInterval(NextInterval);
}
