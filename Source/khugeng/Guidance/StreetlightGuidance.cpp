// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/StreetlightGuidance.h"

AStreetlightGuidance::AStreetlightGuidance()
{
	Light = CreateDefaultSubobject<UPointLightComponent>(TEXT("Light"));
	RootComponent = Light;

	Timeline = CreateDefaultSubobject<UTimelineComponent>(TEXT("Timeline"));

	InitializeLightParameters(FStreetlightGuidanceParameters());
}

void AStreetlightGuidance::InitializeLight(float Duration, float Delay)
{
	float AnimationDuration = GetAnimationDuration(Duration);
	SetupAnimation(AnimationDuration);
	StartTimers(Duration, Delay, AnimationDuration);
}

void AStreetlightGuidance::InitializeLightParameters(FStreetlightGuidanceParameters Params)
{
	Parameters = Params;
	
	Light->SetSourceRadius(Parameters.SourceRadius);
	Light->SetAttenuationRadius(Parameters.AttenuationRadius);
	Light->SetLightColor(Parameters.Color);
	Light->SetIntensityUnits(ELightUnits::Candelas);
	Light->SetIntensity(0.0f);
}

void AStreetlightGuidance::StartTimers(float Duration, float Delay, float AnimationDuration)
{
	double Seconds = UGameplayStatics::GetTimeSeconds(this);

	FTimerManager& TimerManager = GetWorldTimerManager();

	TFunction<void()> F = [this]() {
		PlayIntroAnimation();
		};


	SetTimerOrCall(IntroAnimationTimerHandle, [this]() { PlayIntroAnimation(); }, Delay);
	SetTimerOrCall(OutroAnimationTimerHandle, [this]() { PlayOutroAnimation(); }, Delay + Duration - AnimationDuration);
	SetTimerOrCall(LifetimeTimerHandle, [this]() { DestroySelf(); }, Delay + Duration);
}

float AStreetlightGuidance::GetAnimationDuration(float Lifetime)
{
	// idk just arbitrary
	return std::min(Lifetime * 0.25f, 1.0f);
}

void AStreetlightGuidance::SetupAnimation(float Duration)
{
	UCurveFloat* Curve = NewObject<UCurveFloat>(this);
	FRichCurve& FloatCurve = Curve->FloatCurve;
	AddToCurve(FloatCurve, 0.0f, 0.0f, RCIM_Cubic);
	AddToCurve(FloatCurve, Duration, Parameters.Intensity, RCIM_Cubic);

	FOnTimelineFloat ProgressCallback;
	ProgressCallback.BindUFunction(this, FName("OnTimelineFloat"));
	Timeline->AddInterpFloat(Curve, ProgressCallback);
}

void AStreetlightGuidance::OnTimelineFloat(float Value)
{
	Light->SetIntensity(Value);
}

void AStreetlightGuidance::PlayIntroAnimation()
{
	Timeline->PlayFromStart();
}

void AStreetlightGuidance::PlayOutroAnimation()
{
	Timeline->ReverseFromEnd();
}

void AStreetlightGuidance::DestroySelf()
{
	Destroy();
}
