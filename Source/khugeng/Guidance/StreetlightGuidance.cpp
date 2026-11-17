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
	UE_LOG(LogGuidance, Log, TEXT("Starting timers at %.1fs - Duration = %.1f, Delay = %.1f."), Seconds, Duration, Delay);

	FTimerManager& TimerManager = GetWorldTimerManager();

	TFunction<void()> F = [this]() {
		PlayIntroAnimation();
		};


	SetTimerOrCall(IntroAnimationTimerHandle, ToTFunction<AStreetlightGuidance>(this, &AStreetlightGuidance::PlayIntroAnimation), Delay);
	SetTimerOrCall(OutroAnimationTimerHandle, ToTFunction<AStreetlightGuidance>(this, &AStreetlightGuidance::PlayOutroAnimation), Delay + Duration - AnimationDuration);
	SetTimerOrCall(LifetimeTimerHandle, ToTFunction<AStreetlightGuidance>(this, &AStreetlightGuidance::DestroySelf), Delay + Duration);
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
	UE_LOG(LogGuidance, Log, TEXT("Playing intro animation at %.1fs."), UGameplayStatics::GetTimeSeconds(this));
	Timeline->PlayFromStart();
}

void AStreetlightGuidance::PlayOutroAnimation()
{
	UE_LOG(LogGuidance, Log, TEXT("Playing outro animation at %.1fs."), UGameplayStatics::GetTimeSeconds(this));
	Timeline->ReverseFromEnd();
}

void AStreetlightGuidance::DestroySelf()
{
	UE_LOG(LogGuidance, Log, TEXT("Destroying self at %.1fs."), UGameplayStatics::GetTimeSeconds(this));
	Destroy();
}
