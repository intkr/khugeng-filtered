#include "AmbientPopulationSpawner.h"
#include "AmbientNPCCharacter.h"
#include "AmbientActivityPoint.h"
#include "Components/ArrowComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "NavigationSystem.h"
#include "TimerManager.h"

AAmbientPopulationSpawner::AAmbientPopulationSpawner()
{
	PrimaryActorTick.bCanEverTick = false;
	SpawnArrow = CreateDefaultSubobject<UArrowComponent>(TEXT("SpawnOrigin"));
	SetRootComponent(SpawnArrow);
	SpawnArrow->ArrowColor = FColor::Cyan;
}

void AAmbientPopulationSpawner::BeginPlay()
{
	Super::BeginPlay();
	Random.Initialize(RandomSeed);
	if (bAutoStart) StartSpawning();
}

void AAmbientPopulationSpawner::StartSpawning()
{
	for (TActorIterator<AAmbientPopulationSpawner> It(GetWorld()); It; ++It)
	{
		if (*It != this && It->bOwnsPopulation)
		{
			UE_LOG(LogTemp, Warning, TEXT("%s ignored: use one AmbientPopulationSpawner per level."), *GetName());
			return;
		}
	}
	NPCClasses.RemoveAll([](const TSubclassOf<AAmbientNPCCharacter>& Class) { return !Class; });
	ActivityPoints.RemoveAll([this](const TObjectPtr<AAmbientActivityPoint>& Point) { return !IsValid(Point) || Point->GetWorld() != GetWorld(); });
	if (NPCClasses.IsEmpty() || ActivityPoints.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("%s: assign NPC Classes and Activity Points before Play."), *GetName());
		return;
	}
	bOwnsPopulation = true;
	GetWorldTimerManager().SetTimer(PopulationTimer, this, &AAmbientPopulationSpawner::UpdatePopulationBudget, 1.f, true);
	FailedSpawnAttempts = 0;
	GetWorldTimerManager().SetTimer(SpawnTimer, this, &AAmbientPopulationSpawner::SpawnNext, .5f, true);
}

int32 AAmbientPopulationSpawner::GetSpawnedCount() const
{
	int32 Count = 0;
	for (const AAmbientNPCCharacter* Person : SpawnedPeople) if (IsValid(Person)) ++Count;
	return Count;
}

void AAmbientPopulationSpawner::SpawnNext()
{
	NPCClasses.RemoveAll([](const TSubclassOf<AAmbientNPCCharacter>& Class) { return !Class; });
	if (NPCClasses.IsEmpty()) { GetWorldTimerManager().ClearTimer(SpawnTimer); return; }
	SpawnedPeople.RemoveAll([](const TObjectPtr<AAmbientNPCCharacter>& Person) { return !IsValid(Person); });
	if (GetSpawnedCount() >= FMath::Clamp(NPCCount, 1, 30) || FailedSpawnAttempts >= 20)
	{
		GetWorldTimerManager().ClearTimer(SpawnTimer);
		if (FailedSpawnAttempts >= 20)
			UE_LOG(LogTemp, Error, TEXT("%s: stopped spawning after repeated failures. Check NavMesh coverage and clear spawn positions; call StartSpawning to retry."), *GetName());
		return;
	}
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!Nav) { ++FailedSpawnAttempts; return; }
	// Initial/streamed navigation generation must not consume spawn failure retries.
	if (UNavigationSystemV1::IsNavigationBeingBuiltOrLocked(GetWorld())) return;
	const int32 Index = SpawnedPeople.Num();
	const TSubclassOf<AAmbientNPCCharacter> NPCClass = NPCClasses[Index % NPCClasses.Num()];
	const AAmbientNPCCharacter* Defaults = NPCClass->GetDefaultObject<AAmbientNPCCharacter>();
	const float HalfHeight = Defaults->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const float Radius = Defaults->GetCapsuleComponent()->GetScaledCapsuleRadius();
	SpawnPoints.RemoveAll([this](const TObjectPtr<AActor>& Point) { return !IsValid(Point) || Point->GetWorld() != GetWorld(); });
	const AActor* Origin = SpawnPoints.IsEmpty() ? this : SpawnPoints[bDistributeAcrossSpawnPoints ? (Index + FailedSpawnAttempts) % SpawnPoints.Num() : Random.RandRange(0, SpawnPoints.Num() - 1)].Get();
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		const float Angle = Random.FRandRange(0.f, 2.f * PI);
		const float Offset = FMath::Sqrt(Random.FRand()) * FMath::Max(0.f, SpawnSpreadRadius);
		const FVector Sample = Origin->GetActorLocation() + FVector(FMath::Cos(Angle) * Offset, FMath::Sin(Angle) * Offset, 0);
		FNavLocation Ground;
		if (!Nav->ProjectPointToNavigation(Sample, Ground, FVector(100, 100, 250), &Defaults->GetNavAgentPropertiesRef())) continue;
		const FVector Position = Ground.Location + FVector(0, 0, HalfHeight + 2.f);
		bool bTooClose = false;
		for (const AAmbientNPCCharacter* Other : SpawnedPeople)
			if (IsValid(Other) && FVector::DistSquared2D(Position, Other->GetActorLocation()) < FMath::Square(Radius + Other->GetCapsuleComponent()->GetScaledCapsuleRadius() + 50.f))
				{ bTooClose = true; break; }
		APlayerController* PC = GetWorld()->GetFirstPlayerController();
		if (PC && PC->GetPawn() && FVector::DistSquared2D(Position, PC->GetPawn()->GetActorLocation()) < FMath::Square(200.f)) bTooClose = true;
		if (bTooClose) continue;
		const FTransform Transform(FRotator(0, Random.FRandRange(-180.f, 180.f), 0), Position);
		AAmbientNPCCharacter* Person = GetWorld()->SpawnActorDeferred<AAmbientNPCCharacter>(NPCClass, Transform, this, nullptr,
			ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding);
		if (!Person) continue;
		AAmbientActivityPoint* NearestPoint = nullptr;
		double NearestDistance = TNumericLimits<double>::Max();
		for (AAmbientActivityPoint* Point : ActivityPoints)
		{
			if (!IsValid(Point)) continue;
			const double Distance = FVector::DistSquared(Position, Point->GetActorLocation());
			if (Distance < NearestDistance) { NearestDistance = Distance; NearestPoint = Point; }
		}
		for (AAmbientActivityPoint* Point : ActivityPoints)
			if (IsValid(Point) && NearestPoint && Point->NavigationZone == NearestPoint->NavigationZone) Person->ActivityPoints.Add(Point);
		Person->RandomSeed = Random.RandRange(1, MAX_int32 - 1);
		Person->FinishSpawning(Transform);
		if (!IsValid(Person)) continue;
		SpawnedPeople.Add(Person);
		Person->SetPopulationEnabled(false);
		UpdatePopulationBudget();
		FailedSpawnAttempts = 0;
		return;
	}
	++FailedSpawnAttempts;
}

void AAmbientPopulationSpawner::UpdatePopulationBudget()
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	FVector View = FVector::ZeroVector;
	FRotator Rotation;
	if (PC) PC->GetPlayerViewPoint(View, Rotation);
	TArray<AAmbientNPCCharacter*> Nearby;
	for (AAmbientNPCCharacter* Person : SpawnedPeople)
	{
		if (!IsValid(Person)) continue;
		const bool bAwake = Person->State != EAmbientNPCState::Sleeping;
		const float Range = FMath::Max(500.f, Person->SimulationDistance) + (bAwake ? FMath::Max(0.f, Person->SleepHysteresis) : 0.f);
		if (PC && FVector::DistSquared(Person->GetActorLocation(), View) <= FMath::Square(Range)) Nearby.Add(Person);
		else Person->SetPopulationEnabled(false);
	}
	// Retain already active residents at the budget boundary to avoid rapid switching.
	Nearby.Sort([View](const AAmbientNPCCharacter& A, const AAmbientNPCCharacter& B)
	{
		const float BiasA = A.State == EAmbientNPCState::Sleeping ? 0.f : 500.f;
		const float BiasB = B.State == EAmbientNPCState::Sleeping ? 0.f : 500.f;
		return FVector::Dist(A.GetActorLocation(), View) - BiasA < FVector::Dist(B.GetActorLocation(), View) - BiasB;
	});
	for (int32 Index = 0; Index < Nearby.Num(); ++Index)
		Nearby[Index]->SetPopulationEnabled(Index < FMath::Clamp(MaxActiveNPCs, 1, 30));
}

void AAmbientPopulationSpawner::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	GetWorldTimerManager().ClearTimer(SpawnTimer);
	GetWorldTimerManager().ClearTimer(PopulationTimer);
	bOwnsPopulation = false;
	for (AAmbientNPCCharacter* Person : SpawnedPeople) if (IsValid(Person)) Person->Destroy();
	SpawnedPeople.Reset();
	Super::EndPlay(EndPlayReason);
}
