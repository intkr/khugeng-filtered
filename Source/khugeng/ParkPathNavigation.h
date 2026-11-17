#pragma once
#include "CoreMinimal.h"
#include "NavAreas/NavArea.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavModifierComponent.h"
#include "GameFramework/Actor.h"
#include "ParkPathNavigation.generated.h"

/** Baked paved-ground area. Unit cost keeps ordinary telemetry queries unchanged. */
UCLASS()
class KHUGENG_API UNavArea_ParkPath : public UNavArea
{
	GENERATED_BODY()
public:
	UNavArea_ParkPath();
};

/** Only ambient NPCs opt into this filter; unmarked ground remains a fallback. */
UCLASS()
class KHUGENG_API UParkPedestrianFilter : public UNavigationQueryFilter
{
	GENERATED_BODY()
public:
	UParkPedestrianFilter();
	virtual void InitializeFilter(const ANavigationData& NavData, const UObject* Querier, FNavigationQueryFilter& Filter) const override;
};

/** Compact static modifier batches instead of thousands of individual brush actors. */
UCLASS()
class KHUGENG_API UParkPathModifierComponent : public UNavModifierComponent
{
	GENERATED_BODY()
public:
	UParkPathModifierComponent();
	UPROPERTY(VisibleAnywhere, Category="Park Paths")
	TArray<FBox> LocalBoxes;
	UFUNCTION(BlueprintCallable, Category="Park Paths")
	void SetPathBoxes(const TArray<FBox>& Boxes);
	virtual void CalculateBounds() const override;
	virtual void GetNavigationData(FNavigationRelevantData& Data) const override;
};

UCLASS()
class KHUGENG_API AParkPathRegion : public AActor
{
	GENERATED_BODY()
public:
	AParkPathRegion();
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Park Paths")
	TObjectPtr<UParkPathModifierComponent> PathModifier;
};
