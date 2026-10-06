// Fill out your copyright notice in the Description page of Project Settings.


#include "Guidance/StreetlightGuidance.h"

AStreetlightGuidance::AStreetlightGuidance()
{
	Light = CreateDefaultSubobject<UPointLightComponent>(TEXT("Light"));
	RootComponent = Light;

	Timeline = CreateDefaultSubobject<UTimelineComponent>(TEXT("Timeline"));

	InitializeLightParameters();
}

void AStreetlightGuidance::InitializeLight(float Duration, float Delay)
{
	float AnimationDuration = GetAnimationDuration(Duration);
	SetupAnimation(AnimationDuration);
	StartTimers(Duration, Delay, AnimationDuration);
}

void AStreetlightGuidance::InitializeLightParameters()
{
	Light->SetSourceRadius(0.0f);
	Light->SetAttenuationRadius(1000.0f);
	Light->SetLightColor(FLinearColor(1.0f, 1.0f, 1.0f));
	Light->SetIntensityUnits(ELightUnits::Candelas);
	Light->SetIntensity(0.0f);
}

void AStreetlightGuidance::StartTimers(float Duration, float Delay, float AnimationDuration)
{
	double Seconds = UGameplayStatics::GetTimeSeconds(this);
	UE_LOG(LogGuidance, Log, TEXT("Starting timers at %.1fs - Duration = %.1f, Delay = %.1f."), Seconds, Duration, Delay);

	FTimerManager& TimerManager = GetWorldTimerManager();
	
	SetTimerOrCall(IntroAnimationTimerHandle, &AStreetlightGuidance::PlayIntroAnimation, Delay);
	SetTimerOrCall(OutroAnimationTimerHandle, &AStreetlightGuidance::PlayOutroAnimation, Delay + Duration - AnimationDuration);
	SetTimerOrCall(LifetimeTimerHandle, &AStreetlightGuidance::DestroySelf, Delay + Duration);
}

void AStreetlightGuidance::SetTimerOrCall(FTimerHandle& Handle, void(AStreetlightGuidance::*Function)(), float Delay)
{
	if (Delay <= 0.0f)
	{
		(this->*Function)();
	}
	else
	{
		FTimerManager& TimerManager = GetWorldTimerManager();
		TimerManager.SetTimer(Handle, this, Function, Delay);
	}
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
	FKeyHandle KeyHandle;
	KeyHandle = FloatCurve.UpdateOrAddKey(0.0f, 0.0f);
	FloatCurve.SetKeyInterpMode(KeyHandle, RCIM_Cubic);
	KeyHandle = FloatCurve.UpdateOrAddKey(Duration, Intensity);
	FloatCurve.SetKeyInterpMode(KeyHandle, RCIM_Cubic);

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
