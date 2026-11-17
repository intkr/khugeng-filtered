#include "ParkPathNavigation.h"
#include "NavAreas/NavArea_Default.h"

UNavArea_ParkPath::UNavArea_ParkPath()
{
	DefaultCost = 1.f;
	FixedAreaEnteringCost = 0.f;
	DrawColor = FColor(60, 160, 255);
}

UParkPedestrianFilter::UParkPedestrianFilter()
{
	AddTravelCostOverride(UNavArea_Default::StaticClass(), 15.f);
	AddTravelCostOverride(UNavArea_ParkPath::StaticClass(), 1.f);
}

#include "AI/NavigationModifier.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "Components/SceneComponent.h"

UParkPathModifierComponent::UParkPathModifierComponent()
{
	AreaClass = UNavArea_ParkPath::StaticClass();
	AreaClassToReplace = UNavArea_Default::StaticClass();
	bIncludeAgentHeight = false;
}

void UParkPathModifierComponent::SetPathBoxes(const TArray<FBox>& Boxes)
{
	LocalBoxes = Boxes;
	bBoundsInitialized = false;
	RefreshNavigationModifiers();
}

void UParkPathModifierComponent::CalculateBounds() const
{
	Bounds = FBox(ForceInit);
	const FTransform Transform = GetOwner() ? GetOwner()->GetActorTransform() : FTransform::Identity;
	for (const FBox& Box : LocalBoxes) if (Box.IsValid) Bounds += Box.TransformBy(Transform);
}

void UParkPathModifierComponent::GetNavigationData(FNavigationRelevantData& Data) const
{
	const FTransform Transform = GetOwner() ? GetOwner()->GetActorTransform() : FTransform::Identity;
	for (const FBox& Box : LocalBoxes)
	{
		if (!Box.IsValid) continue;
		FAreaNavModifier Modifier(Box, Transform, UNavArea_ParkPath::StaticClass());
		Modifier.SetAreaClassToReplace(UNavArea_Default::StaticClass());
		Modifier.SetIncludeAgentHeight(false);
		Data.Modifiers.Add(Modifier);
	}
}

AParkPathRegion::AParkPathRegion()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	PathModifier = CreateDefaultSubobject<UParkPathModifierComponent>(TEXT("PathModifier"));
}

void UParkPedestrianFilter::InitializeFilter(const ANavigationData& NavData, const UObject* Querier, FNavigationQueryFilter& Filter) const
{
	Super::InitializeFilter(NavData, Querier, Filter);
	// Paved detours cross more polygons than straight grass shortcuts. Still bounded,
	// and used only by staggered destination requests from the active population.
	Filter.SetMaxSearchNodes(8192);
}
