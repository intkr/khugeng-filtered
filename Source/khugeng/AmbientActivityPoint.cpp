#include "AmbientActivityPoint.h"
#include "Components/ArrowComponent.h"
#include "Engine/World.h"

AAmbientActivityPoint::AAmbientActivityPoint()
{
	PrimaryActorTick.bCanEverTick = false;
	FacingArrow = CreateDefaultSubobject<UArrowComponent>(TEXT("Facing"));
	SetRootComponent(FacingArrow);
	FacingArrow->ArrowColor = FColor(80, 200, 150);
	StandingSlots.Add(FTransform::Identity);
}

int32 AAmbientActivityPoint::GetAvailableSlots() const
{
	if (!bEnabled || (Activity == EAmbientActivity::Conversation && StandingSlots.Num() < 2)) return 0;
	int32 Count = 0;
	for (int32 Index = 0; Index < StandingSlots.Num(); ++Index)
	{
		const TWeakObjectPtr<AActor>* Occupant = Reservations.Find(Index);
		if (!Occupant || !Occupant->IsValid()) ++Count;
	}
	return Count;
}

int32 AAmbientActivityPoint::GetArrivedCount() const
{
	int32 Count = 0;
	for (const TWeakObjectPtr<AActor>& Person : Arrivals) if (Person.IsValid()) ++Count;
	return Count;
}

FTransform AAmbientActivityPoint::GetSlotTransform(int32 Index) const
{
	return StandingSlots.IsValidIndex(Index) ? StandingSlots[Index] * GetActorTransform() : GetActorTransform();
}

int32 AAmbientActivityPoint::Reserve(AActor* Person)
{
	if (!IsValid(Person) || Person->GetWorld() != GetWorld() || !bEnabled) return INDEX_NONE;
	for (const auto& Pair : Reservations) if (Pair.Value.Get() == Person) return Pair.Key;
	if (GetAvailableSlots() == 0) return INDEX_NONE;
	for (int32 Index = 0; Index < StandingSlots.Num(); ++Index)
	{
		const TWeakObjectPtr<AActor>* Occupant = Reservations.Find(Index);
		if (!Occupant || !Occupant->IsValid())
		{
			Reservations.Add(Index, Person);
			return Index;
		}
	}
	return INDEX_NONE;
}

void AAmbientActivityPoint::Release(AActor* Person)
{
	for (auto It = Reservations.CreateIterator(); It; ++It)
		if (!It.Value().IsValid() || It.Value().Get() == Person) It.RemoveCurrent();
	Arrivals.Remove(Person);
	for (auto It = Arrivals.CreateIterator(); It; ++It) if (!It->IsValid()) It.RemoveCurrent();
}

void AAmbientActivityPoint::MarkArrived(AActor* Person)
{
	if (!IsValid(Person)) return;
	for (const auto& Pair : Reservations)
	{
		if (Pair.Value.Get() != Person) continue;
		const int32 Before = GetArrivedCount();
		Arrivals.Add(Person);
		if (Before < 2 && GetArrivedCount() >= 2) ConversationStartTime = GetWorld()->GetTimeSeconds();
		break;
	}
}

bool AAmbientActivityPoint::IsReservedBy(AActor* Person, int32 Index) const
{
	const TWeakObjectPtr<AActor>* Occupant = Reservations.Find(Index);
	return bEnabled && StandingSlots.IsValidIndex(Index) && Occupant && Occupant->IsValid() && Occupant->Get() == Person;
}

bool AAmbientActivityPoint::IsSpeakingTurn(int32 Slot, double Now) const
{
	// Rotate the speaking role among present people, not among empty/reserved slots.
	TArray<int32> Present;
	for (const auto& Pair : Reservations)
		if (Pair.Value.IsValid() && Arrivals.Contains(Pair.Value)) Present.Add(Pair.Key);
	Present.Sort();
	if (Present.Num() < 2) return false;
	const int32 Turn = FMath::FloorToInt(FMath::Max(0.0, Now - ConversationStartTime) / 5.0) % Present.Num();
	return Present[Turn] == Slot;
}
