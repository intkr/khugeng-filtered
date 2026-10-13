// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Components/SplineComponent.h"

#include "GuidanceUtils.h"
#include "StreetlightGuidance.h"
#include "StreetlightGraph.h"
#include "LinearMovementGuidance.h"

#include "GuidanceSubsystem.generated.h"

UCLASS()
class KHUGENG_API UGuidanceSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UGuidanceSubsystem();

	void OnWorldBeginPlay(UWorld& InWorld) override;

	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Load Spawnpoints for Streetlight Guidance"))
	void LoadStreetlightSpawnpoints(const TArray<USplineComponent*>& Splines, const TArray<FVector>& Locations);
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Load Bird Guidance"))
	void LoadBirdGuidanceClasses(const TArray<TSubclassOf<ALinearMovementGuidance>>& BirdTypes);

	// Spawns a guidance Actor.
	// An optional parameter to specify a desired type of guidance may be added in the future
	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Randomly Provide Environmental Guidance"))
	void ProvideGuidance(FVector Location, FVector Destination);

	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Provide Environmental Guidance (Birds)"))
	void ProvideBirdGuidance(FVector Location, FVector Destination, FLinearMovementGuidanceParameters Parameters);

	UFUNCTION(BlueprintCallable, Category = "Guidance", meta = (DisplayName = "Provide Environmental Guidance (Streetlights)"))
	void ProvideLightGuidance(FVector Location, FVector Destination, FVector Offset = FVector(0.0, 0.0, 359.0));

private:
	void SpawnStreetlights(TArray<FVector>& SpawnLocations, FVector Offset) const;

	UPROPERTY()
	TObjectPtr<UStreetlightGraph> StreetlightGraph;

	UPROPERTY()
	TArray<TSubclassOf<ALinearMovementGuidance>> BirdClasses;

	// arbitrary light parameters
	const int32 MaxLightsPerRequest = 5;
	const float LightLifetime = 10.0f;
	const float LightAnimationDelay = 1.0f;
};
