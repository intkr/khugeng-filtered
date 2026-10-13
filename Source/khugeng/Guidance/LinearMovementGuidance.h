// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveVector.h"
#include "Components/TimelineComponent.h"
#include "Kismet/GameplayStatics.h"

#include "Guidance.h"
#include "GuidanceUtils.h"

#include "LinearMovementGuidance.generated.h"


USTRUCT(BlueprintType)
struct FLinearMovementGuidanceParameters
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector2D HeightRange = FVector2D(500.0, 800.0);
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double Scale = 1.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double Speed = 200.0;
};

/**
 *
 */
UCLASS()
class KHUGENG_API ALinearMovementGuidance : public AGuidance
{
	GENERATED_BODY()

public:
	ALinearMovementGuidance();

	void InitializeGuide(float Duration, FLinearMovementGuidanceParameters Parameters);

	UFUNCTION(BlueprintImplementableEvent)
	void UpdateOpacity(float Opacity);

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite)
	TObjectPtr<USkeletalMeshComponent> Mesh;

private:
	void StartTimers(float Duration, float AnimationDuration);
	float GetFadeAnimationDuration(float Lifetime) const;
	void SetupFadeAnimation(float Duration);

	void PlayIntroAnimation();
	void PlayOutroAnimation();
	// Wrapper for 'Destroy()' to match the 'void()' signature required from 'SetTimer()'.
	void DestroySelf();

	void ScaleMesh(double ScalarScale);
	void SetupMovement(float Duration, double Speed);
	UFUNCTION()
	void UpdateLocation(FVector Location);
	void PlayMovementAnimation();

	UPROPERTY()
	TObjectPtr<UTimelineComponent> FadeTimeline;

	UPROPERTY()
	TObjectPtr<UTimelineComponent> MovementTimeline;

	UPROPERTY()
	FTimerHandle LifetimeTimerHandle;

	UPROPERTY()
	FTimerHandle FadeOutTimerHandle;
};
