// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "Components/PointLightComponent.h"
#include "Components/TimelineComponent.h"
#include "Kismet/GameplayStatics.h"

#include "Guidance.h"
#include "GuidanceUtils.h"

#include "StreetlightGuidance.generated.h"

/**
 * 
 */
UCLASS()
class KHUGENG_API AStreetlightGuidance : public AGuidance
{
	GENERATED_BODY()
	
public:
	AStreetlightGuidance();
	void InitializeLight(float Duration, float Delay = 0.0f);

private:
	void InitializeLightParameters();
	void StartTimers(float Duration, float Delay, float AnimationDuration);
	void SetTimerOrCall(FTimerHandle& Handle, void (AStreetlightGuidance::*Function)(), float Delay);
	float GetAnimationDuration(float Lifetime);
	void SetupAnimation(float Duration);
	
	UFUNCTION()
	void OnTimelineFloat(float Value);

	void PlayIntroAnimation();
	void PlayOutroAnimation();
	// Wrapper for 'Destroy()' to match the 'void()' signature required from 'SetTimer()'.
	void DestroySelf();

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UPointLightComponent> Light;

	UPROPERTY()
	TObjectPtr<UTimelineComponent> Timeline;

	UPROPERTY()
	FTimerHandle LifetimeTimerHandle;

	UPROPERTY()
	FTimerHandle IntroAnimationTimerHandle;

	UPROPERTY()
	FTimerHandle OutroAnimationTimerHandle;

	// arbitrary
	const float Intensity = 500.0f;
};
